using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #233 budget and significance (docs/design/quality-lod.md §8.3), --budget. The effect's budget settings reach the
// root render configuration ("budget"); the project's budget groups round-trip through the project settings file.
// In the native runtime (LIBERAFX_NATIVE_TEST_LIBRARY or the preview library) a shared effect world holding four CPU
// fountains under a profile with budgetEffects = 2 lets the two nearest run and hides (or stops) the others; moving the
// view swaps them after the minimum hold; Never is always kept; a group limit applies to its members only; and the
// same inputs give the same states frame by frame.
internal static class BudgetTests
{
    public static void Run()
    {
        RenderTargets.ResetCurrent();
        Package();
        Settings();
        Native();
        Statistics();
        Console.WriteLine("Budget: package settings, project groups, ranking, Hide/Stop/Never, groups, hold, removal, " +
                          "determinism and the Statistics budget lines passed.");
    }

    private static GraphSnapshot Fountain(out Guid system)
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj");
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        var root = LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        system = root.Nodes.First(node => node.Kind.Value == "CpuParticle").Id;
        return root;
    }

    // The Statistics card and libera_statistics: the effect's settings and costs; with a profile, why it would disappear.
    private static void Statistics()
    {
        var root = DrawLevelsEdits.SetBudget(Fountain(out _), new EffectBudget("Ambient", 3, EffectBudget.Hide));
        var library = Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath();
        var free = EffectStatisticsMeasurement.Measure(root, library, 1).Budget!;
        Require(!free.ProfileUsed && !free.Reduced && free.Settings.Group == "Ambient" && free.Settings.Priority == 3,
            "Without a profile the budget row has the settings and nothing reduced.");
        Require(free.Lines().Any(line => line.Contains("No runtime profile")), "Without a profile the card says unlimited.");
        var none = EffectStatisticsMeasurement.Measure(root, library, 1, 60, "[profile]\nname = Desktop\n").Budget!;
        Require(none.ProfileUsed && !none.Limited && !none.Reduced && none.RunFrames == 60, "A profile without numbers limits nothing.");

        var particles = EffectStatisticsMeasurement.Measure(root, library, 1, 60, "[budget.Ambient]\ncpuParticles = 5\n");
        var budget = particles.Budget!;
        Console.WriteLine("Budget statistics: " + string.Join(" | ", budget.Lines()));
        Require(budget.Reduced && budget.HiddenFrames > 0 && budget.Reason == "groupCpuParticles",
            $"Over the group's CPU particles it is hidden: {budget.Reason}, hidden {budget.HiddenFrames}.");
        Require(budget.Group is { Name: "Ambient" } group && group.Limits[1] == 5 && group.Limits[0] == ulong.MaxValue,
            "The group row names its limits (unset = unlimited).");
        Require(budget.ReasonText().StartsWith("group Ambient cpuParticles (", StringComparison.Ordinal) &&
                budget.ReasonText().EndsWith(" of 5)", StringComparison.Ordinal), "Reason text: " + budget.ReasonText());
        var json = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(particles));
        Require(json.Contains("\"reason\":\"groupCpuParticles\"") && json.Contains("\"hiddenFrames\""), "libera_statistics budget: " + json);

        var stopped = EffectStatisticsMeasurement.Measure(DrawLevelsEdits.SetBudget(root, new EffectBudget("Ambient", 0, EffectBudget.Stop)),
            library, 1, 60, "[budget.Ambient]\neffects = 0\n").Budget!;
        Require(stopped.StoppedFrames > 0 && stopped.RunFrames == 0 && stopped.FirstReducedSeconds < 0.02 && stopped.Reason == "groupEffects",
            $"effects = 0 stops it from the first frame: stopped {stopped.StoppedFrames}, {stopped.Reason}.");
        var world = EffectStatisticsMeasurement.Measure(root, library, 1, 60, "[limits]\nmaxCpuParticles = 5\n").Budget!;
        Require(world.Reason == "worldCpuParticles" && world.WorldLimits[1] == 5 && world.Group is null,
            "A world limit is named as such (the group has no numbers): " + world.Reason);
    }

    private static byte[] Compile(GraphSnapshot root, EffectBudget budget) =>
        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DrawLevelsEdits.SetBudget(root, budget)));

    private static void Package()
    {
        var root = Fountain(out _);
        string? Budget(EffectBudget budget)
        {
            using var render = JsonDocument.Parse(SpawnableGroupPackage.Compile(DrawLevelsEdits.SetBudget(root, budget)).RootRenderConfiguration);
            return render.RootElement.TryGetProperty(DrawLevelsLowering.BudgetProperty, out var value) ? value.GetRawText() : null;
        }
        Require(Budget(EffectBudget.Default) is null, "The default budget settings write nothing.");
        Require(DrawLevelsEdits.SetBudget(root, EffectBudget.Default).LodLevels is null, "The default budget settings store nothing.");
        Require(Budget(new EffectBudget("Ambient", 5, EffectBudget.Stop)) == "{\"group\":\"Ambient\",\"priority\":5,\"whenOver\":\"stop\"}",
            "The group, priority and When over budget reach the package.");
        Require(Budget(new EffectBudget(null, 0, EffectBudget.Never)) == "{\"whenOver\":\"never\"}", "Only what differs is written.");
        var stored = DrawLevelsEdits.SetBudget(root, new EffectBudget(" Ambient ", -3, EffectBudget.Hide));
        Require(DrawLevelsEdits.Budget(stored) == new EffectBudget("Ambient", -3, EffectBudget.Hide), "The group name is trimmed and kept.");
        Require(DrawLevels.ParseScope(DrawLevels.SerializeScope(stored.LodLevels))?.Budget == DrawLevelsEdits.Budget(stored),
            "The budget settings round-trip with the effect's LOD settings.");
        Rejected(() => DrawLevelsEdits.SetBudget(root, new EffectBudget("Bad/Name")), "A group name with '/'");
        Rejected(() => DrawLevelsEdits.SetBudget(root, new EffectBudget(null, 2_000_000)), "A priority past 1000000");
        Rejected(() => DrawLevelsEdits.SetBudget(root, new EffectBudget(null, 0, "drop")), "An unknown When over budget");
    }

    private static void Settings()
    {
        var directory = Path.Combine(Path.GetTempPath(), "libera-budget-" + Guid.NewGuid().ToString("N"));
        var path = Path.Combine(directory, ProjectSettingsFile.FileName);
        try
        {
            ProjectSettingsFile.Save(path, new ProjectSettings(BudgetGroups: ["Ambient", "Combat"]));
            Require(ProjectSettingsFile.Load(path).EffectiveBudgetGroups.SequenceEqual(["Ambient", "Combat"]), "Budget groups round-trip.");
            ProjectSettingsFile.Save(path, ProjectSettings.Empty);
            Require(!File.ReadAllText(path).Contains("budgetGroups"), "No groups, nothing written.");
            Rejected(() => QualityLevels.ValidateBudgetGroups(["A", "A"]), "Duplicate group names");
        }
        finally
        {
            if (Directory.Exists(directory)) Directory.Delete(directory, true);
        }
    }

    // ---- native -----------------------------------------------------------------------------------------------------

    private const uint Run_ = 0, Hidden = 1, Stopped = 2;

    private static void Native()
    {
        var root = Fountain(out var system);
        using var native = new NativeApi();
        var hide = Compile(root, EffectBudget.Default);
        var stop = Compile(root, new EffectBudget(null, 0, EffectBudget.Stop));
        var never = Compile(root, new EffectBudget(null, 0, EffectBudget.Never));
        var grouped = Compile(root, new EffectBudget("Ambient", 0, EffectBudget.Hide));
        var systemId = system.ToByteArray(true);

        // Four fountains at x = 0, 10, 20, 30; the view at x = -5, then (frame 60) at x = 35. budgetEffects = 2.
        uint[][] Play(byte[][] packages, string profile, out ulong[][] particles, Func<int, double>? view = null)
        {
            var states = new uint[120][];
            particles = new ulong[120][];
            using var world = native.World(profile);
            var hosts = packages.Select((bytes, index) => native.Host(bytes, index * 10.0)).ToArray();
            try
            {
                for (var frame = 0; frame < states.Length; ++frame)
                {
                    native.Views(world.Handle, view?.Invoke(frame) ?? (frame < 60 ? -5 : 35));
                    native.Advance(world.Handle, hosts, frame / 60.0, frame == 0 ? 0 : 1 / 60.0);
                    states[frame] = hosts.Select(host => native.Budget(host).State).ToArray();
                    particles[frame] = hosts.Select(host => (ulong)native.CpuParticles(host, systemId)).ToArray();
                }
            }
            finally
            {
                foreach (var host in hosts) native.Release(host);
            }
            return states;
        }
        static string Line(uint[] states) => string.Join(",", states);

        const string Effects2 = "[limits]\nbudgetEffects = 2\n";
        // No budget (the default) and an explicitly unlimited one: nothing is ranked, every instance runs, no serial.
        foreach (var unlimited in new[] { "[profile]\nname = Desktop\n", "[limits]\nbudgetEffects = unlimited\n[budget.Ambient]\neffects = unlimited\n" })
        {
            var free = Play([hide, hide, hide, grouped], unlimited, out _);
            Require(free.All(states => Line(states) == "0,0,0,0"), "Without a budget every instance runs.");
        }
        using (var world = native.World("[limits]\nbudgetEffects = unlimited\n"))
        {
            var host = native.Host(hide, 0);
            try
            {
                native.Advance(world.Handle, [host], 0, 0);
                Require(native.Budget(host).Serial == 0, "Without a budget the world does no ranking work.");
            }
            finally { native.Release(host); }
        }
        var hidden = Play([hide, hide, hide, hide], Effects2, out var hiddenParticles);
        Require(Line(hidden[30]) == "0,0,1,1", "The two nearest run, the others are hidden: " + Line(hidden[30]));
        Require(hiddenParticles[59][3] > 0, "A hidden instance keeps simulating.");
        // The view moves at frame 60: the far pair is now the most significant. The hidden ones were hidden for
        // longer than the hold, so they return at once and push the others out.
        Require(Line(hidden[61]) == "1,1,0,0", "Moving the view swaps them: " + Line(hidden[61]));
        Require(Play([hide, hide, hide, hide], Effects2, out _).Zip(hidden).All(pair => pair.First.SequenceEqual(pair.Second)),
            "The same inputs give the same states every frame.");

        // The view goes back at frame 65: the near pair was reduced at frame 60 (1.0 s) and stays reduced for the
        // 0.5 s hold (until frame 90), even though it is the most significant again.
        var held = Play([hide, hide, hide, hide], Effects2, out _, frame => frame < 60 || frame >= 65 ? -5 : 35);
        Require(Line(held[66]) == "1,1,0,0" && Line(held[89]) == "1,1,0,0", "A reduced instance is held 0.5 s: " + Line(held[66]));
        Require(Line(held[90]) == "0,0,1,1", "After the hold it returns: " + Line(held[90]));

        var stopped = Play([stop, stop, stop, stop], Effects2, out var stoppedParticles);
        Require(Line(stopped[30]) == "0,0,2,2", "Stop instances are stopped: " + Line(stopped[30]));
        Require(stoppedParticles[59][2] == 0 && stoppedParticles[59][3] == 0 && stoppedParticles[59][0] > 0,
            "A stopped instance has no particles: " + string.Join(",", stoppedParticles[59]));
        Require(Line(stopped[61]) == "2,2,0,0", "Stopped ones come back when the view moves: " + Line(stopped[61]));
        Require(stoppedParticles[61][2] < stoppedParticles[59][0], "They come back empty, without a burst.");

        // Never is always kept (and counted): with the far one Never, only one other runs.
        var kept = Play([hide, hide, hide, never], Effects2, out _);
        Require(Line(kept[30]) == "0,1,1,0", "Never is kept and counted: " + Line(kept[30]));

        // A group limit applies to its members: Ambient allows one effect; the world allows all.
        var groups = Play([grouped, grouped, hide, hide], "[limits]\nbudgetEffects = 10\n[budget.Ambient]\neffects = 1\n", out _);
        Require(Line(groups[30]) == "0,1,0,0", "The group keeps one of its members: " + Line(groups[30]));
        // A tier section replaces the group's number at that tier (the hosts are at High).
        var tiered = Play([grouped, grouped, hide, hide], "[budget.Ambient]\neffects = 1\n[tier.High.budget.Ambient]\neffects = 2\n", out _);
        Require(Line(tiered[30]) == "0,0,0,0", "[tier.High.budget.Ambient] applies at High: " + Line(tiered[30]));

        // Removing the budget brings every reduced instance back at once, also ones the world does not advance again.
        using (var world = native.World(Effects2))
        {
            var hosts = Enumerable.Range(0, 4).Select(index => native.Host(hide, index * 10.0)).ToArray();
            try
            {
                native.Views(world.Handle, -5);
                native.Advance(world.Handle, hosts, 0, 0);
                Require(Line(hosts.Select(host => native.Budget(host).State).ToArray()) == "0,0,1,1", "Two are hidden first.");
                native.ClearBudget(world.Handle);
                Require(Line(hosts.Select(host => native.Budget(host).State).ToArray()) == "0,0,0,0",
                    "Without the budget every instance runs before the next advance.");
                native.Advance(world.Handle, [hosts[0]], 1 / 60.0, 1 / 60.0);
                Require(Line(hosts.Select(host => native.Budget(host).State).ToArray()) == "0,0,0,0",
                    "Instances not advanced after the budget went stay running.");
            }
            finally
            {
                foreach (var host in hosts) native.Release(host);
            }
        }

        // A game override of the priority wins over distance.
        using (var world = native.World(Effects2))
        {
            var hosts = Enumerable.Range(0, 3).Select(index => native.Host(hide, index * 10.0)).ToArray();
            try
            {
                native.Check(native.SetPriority(hosts[2], 7, 1), "set priority");
                native.Views(world.Handle, -5);
                native.Advance(world.Handle, hosts, 0, 0);
                Require(Line(hosts.Select(host => native.Budget(host).State).ToArray()) == "0,1,0", "Priority 7 keeps the farthest.");
                var report = native.Budget(hosts[2]);
                Require(report.Priority == 7 && report.Serial != 0, "The report names the effective priority and a serial.");
                native.Check(native.Usage(world.Handle, out var usage), "usage");
                Require(usage.Used0 == 2 && usage.Limit0 == 2 && usage.Limit1 == ulong.MaxValue && usage.Hidden == 1,
                    "The usage counts the running ones and the hidden; an unset limit is unlimited.");
                Require(native.SetPriority(hosts[0], 2_000_000, 1) != 0, "A priority past 1000000 is refused.");
            }
            finally
            {
                foreach (var host in hosts) native.Release(host);
            }
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Rejected(Action action, string what)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(what + " was accepted.");
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Report
    {
        public uint State, Reason;
        public int Priority;
        public uint Reserved;
        public double Distance, Since;
        public ulong Serial, Cost0, Cost1, Cost2;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct UsageData
    {
        public ulong Used0, Used1, Used2, Limit0, Limit1, Limit2;
        public uint Hidden, Stopped;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Frame
    {
        public ulong Host;
        public double Time, Delta;
        public int Result;
        public uint Reserved;
    }

    private sealed class WorldHandle(NativeApi api, ulong handle, ulong profile) : IDisposable
    {
        public ulong Handle { get; } = handle;
        public void Dispose()
        {
            api.Check(api.ReleaseWorld(Handle), "release world");
            if (profile != 0) api.Check(api.ReleaseProfile(profile), "release profile");
        }
    }

    private sealed class NativeApi : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        public WorldHandle World(string profileText)
        {
            Check(Export<CreateWorld>("libera_effect_world_create")(16, 0, out var world), "create world");
            var text = Encoding.UTF8.GetBytes(profileText);
            var error = new byte[256];
            Check(Export<ParseProfile>("libera_runtime_profile_parse")(text, (uint)text.Length, out var profile, error, (uint)error.Length),
                "parse profile " + Encoding.UTF8.GetString(error).TrimEnd('\0'));
            Check(Export<SetProfileBudget>("libera_effect_world_set_profile_budget")(world, profile), "set profile budget");
            return new WorldHandle(this, world, profile);
        }

        public void ClearBudget(ulong world) => Check(Export<SetProfileBudget>("libera_effect_world_set_profile_budget")(world, 0), "clear budget");

        public ulong Host(byte[] package, double x)
        {
            Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create host");
            var matrix = new double[] { 1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, 0 };
            Check(Export<SetOwner>("libera_spawnable_host_set_owner_matrix")(host, matrix), "owner matrix");
            return host;
        }

        public void Views(ulong world, double x) =>
            Check(Export<SetViews>("libera_effect_world_set_views")(world, [x, 0, 0], 1), "set views");

        public void Advance(ulong world, ulong[] hosts, double time, double delta)
        {
            var frames = hosts.Select(host => new Frame { Host = host, Time = time, Delta = delta }).ToArray();
            Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, (uint)frames.Length, frames.Max(entry => entry.Delta)), "advance");
            foreach (var frame in frames) Check(frame.Result, "frame");
        }

        public Report Budget(ulong host)
        {
            Check(Export<HostBudget>("libera_spawnable_host_budget")(host, out var report), "host budget");
            return report;
        }

        public int SetPriority(ulong host, int priority, uint overridePriority) =>
            Export<SetBudgetPriority>("libera_spawnable_host_set_budget_priority")(host, priority, overridePriority);

        public int Usage(ulong world, out UsageData usage) => Export<WorldUsage>("libera_effect_world_budget_usage")(world, out usage);

        public uint CpuParticles(ulong host, byte[] system)
        {
            Check(Export<ParticleCount>("libera_spawnable_host_cpu_particle_count")(host, system, out var count), "particle count");
            return count;
        }

        public void Release(ulong host) => Check(Export<ReleaseHandle>("libera_spawnable_host_release")(host), "release host");
        public int ReleaseWorld(ulong world) => Export<ReleaseHandle>("libera_effect_world_release")(world);
        public int ReleaseProfile(ulong profile) => Export<ReleaseHandle>("libera_runtime_profile_release")(profile);
        public void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        public void Dispose() => NativeLibrary.Free(_library);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateWorld(uint maximumEffects, ulong workerThreads, out ulong world);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParseProfile(byte[] text, uint length, out ulong profile, byte[] error, uint capacity);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProfileBudget(ulong world, ulong profile);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] values);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetViews(ulong world, double[] positions, uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceWorld(ulong world, [In, Out] Frame[] frames, uint count, double worldDelta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostBudget(ulong host, out Report report);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBudgetPriority(ulong host, int priority, uint overridePriority);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldUsage(ulong world, out UsageData usage);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleCount(ulong host, byte[] system, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseHandle(ulong handle);
    }
}
