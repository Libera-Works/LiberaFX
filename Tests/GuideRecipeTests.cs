using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// The guide answers some wishes of #346, #347, #532 and #533 with a few lines of text instead of a new node. Here those lines are read from the guide, in both
// languages, and played: what the guide promises is measured.
internal static class GuideRecipeTests
{
    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var language in new[] { "", "ja/" })
            {
                NowAndThen(library, language);
                ShapeInTime(library, language);
                SwayAndWind(library, language);
                Layers(library, language);
            }
            StarFacesTheCamera(library);
            OneTime(library);
            TrailAfterTheLastParticle(library);
        }
        finally { NativeLibrary.Free(library); }
    }

    // #347 (8): an event now and then, as often in a slow game as in a fast one.
    private static void NowAndThen(nint library, string language)
    {
        var lines = Recipe(language + "point-sets.md", "now-and-then");
        foreach (var steps in new[] { 30, 60, 144 })
        {
            // Position X counts the steps with an event.
            var effect = Effect(256, ["own = particle.read()", "recipe = group()", "count = group(Before: own, Now: recipe)"], "count", [("recipe", lines),
                ("count", ["Before : input Vector3 = (0, 0, 0)", "Now : input Scalar = 0", "at = breakVector3(Before)", "output Counted = vector3(at.x + Now, 0, 0)"])]);
            var (places, _) = Play(library, effect, "P", 5, steps);
            var average = places.Average(place => place.X);
            Require(places.Length == 256 && average is > 28 and < 32, $"{language}: 6 times a second are {average:0.0} in 5 seconds at {steps} steps a second.");
            Require(places.Select(place => place.X).Distinct().Count() > 8, "Each particle has its own moments.");
        }
    }

    // #347 (13): a shape turns with the time where the particles read it, and not in the model.
    private static void ShapeInTime(nint library, string language)
    {
        var (places, _) = Play(library, Effect(1, ["point = (1, 2, 0)", "recipe = group(Place: point)"], "recipe", [("recipe", Recipe(language + "point-sets.md", "shape-in-time"))]), "P", 1, 60);
        // 2 m up, 0.25 turns a metre a second, 1 second: half a turn.
        Require(places is [var place] && Math.Abs(place.X + 1) < .02 && Math.Abs(place.Y - 2) < 1e-4 && Math.Abs(place.Z) < .2, $"{language}: after a second the point at 2 m has made half a turn: {string.Join(", ", places)}.");
    }

    // #532: every particle sways at its own pace, and one wind of the Effect Graph reaches all of them.
    private static void SwayAndWind(nint library, string language)
    {
        var (sway, wind) = (Recipe(language + "cpu-particles.md", "sway-and-wind"), Recipe(language + "cpu-particles.md", "sway-and-wind", 1));
        var (places, _) = Play(library, Effect(256, ["sway = group()"], "sway", [("sway", sway)]), "P", 7, 60);
        Require(places.All(place => Math.Abs(place.X) <= .45 && place.Y == 0 && Math.Abs(place.Z) <= .45 * .7) && places.Average(place => place.X) is > -.06 and < .06 &&
            places.Max(place => place.X) > .4 && places.Min(place => place.X) < -.4 && places.Select(place => place.X).Distinct().Count() > 250, $"{language}: each particle has a sway of its own.");
        (places, _) = Play(library, Effect(16, ["Wind : input Vector3", "same = Wind * 1"], "same", [("wind", wind)], ["wind = group()"], ", update.Wind: wind"), "P", 7, 60);
        Require(places.All(place => Math.Abs(place.X - (.42 + .28 * Math.Sin(7 * .8))) < .01 && place.Y == 0 && place.Z == 0), $"{language}: one wind for all: {places[0]}.");
    }

    // #533: one particle system, whose particles choose their layer from a table when they are born.
    private static void Layers(nint library, string language)
    {
        var (places, _) = Play(library, Effect(4000, [], "", [("P/spawn/layer", Recipe(language + "cpu-particles.md", "layers"))],
            spawn: ["layer = group(Place: place)", "place = randomVector3(sampleIndex: 3, min: (-0.5, -0.5, -0.5), max: (0.5, 0.5, 0.5))"],
            born: ", position: layer.Position, size: layer.Size, color: layer.Color"), "P", .5, 60);
        foreach (var (name, size, depth, width, share) in new[] { ("near", .16, -6.0, 6.0, .04), ("middle", .09, 0.0, 14.0, .28), ("far", .06, 12.0, 40.0, .68) })
        {
            var own = places.Where((_, index) => Math.Abs(Sizes[index] - size) < 1e-5).ToArray();
            Require(Math.Abs(own.Length / 4000d - share) < .03 && own.All(place => Math.Abs(place.Z - depth) <= 2.51 && Math.Abs(place.X) <= width / 2 + .01) && own.Max(place => place.X) > width * .4,
                $"{language}: the layer {name} has {own.Length} of 4000 particles, where its row of the table says.");
        }
    }

    // #347 (12): the star of the sample opens to the camera, and without a camera as before.
    private static void StarFacesTheCamera(nint library)
    {
        var sample = BundledSamples.Open("CpuPointSetFireworks");
        (double Along, double Across, double Middle) Spread(double[]? camera)
        {
            var (places, _) = Play(library, sample, "Outline", 1.6, 60, camera);
            Require(places.Length > 0, "The rocket has opened.");
            double Range(Func<(double X, double Y, double Z), double> lane) => places.Max(lane) - places.Min(lane);
            return (Range(place => place.Z), Range(place => place.X), places.Average(place => place.X));
        }
        var none = Spread(null);
        Require(none.Across > 5 && none.Along < 1, $"Without a camera the star is seen from the front (Z): {none}.");
        // The columns are Right, Up, Forward and Position: the camera stands on the X axis and looks back along it.
        var side = Spread([0, 0, -1, 30, 0, 1, 0, 5, 1, 0, 0, 0, 0, 0, 0, 1]);
        Require(side.Along > 5 && side.Across < 1, $"A camera at the side sees the star, not a line: {side}.");
        Require(Math.Abs(side.Middle - none.Middle) < 1, $"The star opens where the rocket was, and not at the camera: {none}, {side}.");
    }

    // #346: one Scalar with a name is the time of the Field and of the particles.
    private static void OneTime(nint library)
    {
        foreach (var moment in new[] { .5, 1.0 })
        {
            var effect = Effect(8, ["When : input Scalar = 0", "own = particle.read()", "blast = particle.worldField(field: 'Blast')", "emitterInput = particle.emitterInput()",
                    "count = group(Before: own, Force: blast.force, Time: emitterInput.time, When: When)"], "count",
                [("count", ["Before : input Vector3 = (0, 0, 0)", "Force : input Vector3 = (0, 0, 0)", "Time : input Scalar = 0", "When : input Scalar = 0", "at = breakVector3(Before)", "push = breakVector3(Force)",
                    "output Counted = vector3(at.x + (push.x > 0 ? 1 : 0), at.y + (Time >= When ? 1 : 0), 0)"])],
                main: [$"seconds = {Number(moment)}", "When = seconds", "worldField = fieldLayer()"], pins: ", update.When: seconds",
                field: "worldField.publishAttractor(fieldName: 'Blast', radius: 500, strength: 5, forceMode: .Wind, direction: (1, 0, 0), duration: 10, delay: moment)\nmoment = namedRerouteUsage(name: 'When')");
            var (places, _) = Play(library, effect, "P", 2, 60);
            Require(places.All(place => Math.Abs(place.X - place.Y) <= 2 && Math.Abs(place.Y - (2 - moment) * 60) <= 2), $"The Field and the particles begin at {moment} s: steps with a push and steps after the moment {places[0]}.");
        }
    }

    // #347 (9): a group or an effect ends with its last particle; with a Life Time it stays for the ribbon of that particle.
    private static void TrailAfterTheLastParticle(nint library)
    {
        double End(string[] more) => Play(library, Effect(4, ["own = particle.read()"], "own", [], main: more, life: 0.5), "P", 3, 60).Finished;
        var (bare, kept) = (End([]), End(["lifeTime(seconds: 1.5)"]));
        Require(bare is > .4 and < .7 && kept is > 1.4 and < 1.7, $"The effect ends with its last particle ({bare} s), and with a Life Time then ({kept} s).");
    }

    // ---- An effect of one particle system P: its spawn writes a life, its update what the test gives.

    private static GraphSnapshot Effect(int burst, string[] update, string position, (string Name, string[] Lines)[] codeNodes, string[]? main = null, string pins = "", string? field = null, double life = 100, string[]? spawn = null, string born = "")
    {
        var graphs = new Dictionary<string, object>
        {
            ["main"] = new { code = new[] { $"P = particles(emitterMatrix: ownerMatrix, capacity: {burst}{pins})", "ownerMatrix = ownerMatrix()" }.Concat(main ?? []).ToArray() },
            ["P"] = new { code = new[] { "emission = emission()", "spawn = particle.spawn()", "update = particle.update()", "cpuSpriteRenderer = particle.spriteRenderer()" } },
            ["P/emission"] = new { code = new[] { "emissionStart = emissionStart()", "on emissionStart {", $"  initialBurst = burst(value: {burst})", "}", "output `Spawn requests` = initialBurst" } },
            ["P/spawn"] = new { code = new[] { "spawn = particle.stageEvent()", "on spawn {", $"  particle.write(life: lasts{born})", "}", $"lasts = {Number(life)}" }.Concat(spawn ?? []).ToArray() },
            ["P/cpuSpriteRenderer"] = new { code = new[] { "renderParticle = render.particle()", "render.output(position: renderParticle, size: renderParticle.size, color: renderParticle.color)" } },
            ["P/update"] = new { code = new[] { "update = particle.stageEvent()", "on update {", position.Length == 0 ? "  particle.write()" : $"  particle.write(position: {position})", "}" }.Concat(update).ToArray() }
        };
        foreach (var (name, lines) in codeNodes) graphs[name.Contains('/') || name == "wind" ? name : "P/update/" + name] = new { code = lines, settings = new { view = "code" } };
        if (field is not null) graphs["worldField"] = new { code = field.Split('\n') };
        var text = JsonSerializer.Serialize(new { format = 1, assetId = Guid.NewGuid(), settings = new { AutoDestroyWhenIdle = true }, graphs });
        return EffectReader.ReadToOpen(EffectFile.Read(text)).Graph;
    }

    // The lines of the code block below a heading, for a Code node.
    private static string[] Recipe(string page, string anchor, int block = 0)
    {
        var text = File.ReadAllText(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "docs", "site", page)).Replace("\r\n", "\n");
        var heading = text.IndexOf("{#" + anchor + "}", StringComparison.Ordinal);
        Require(heading >= 0, $"{page} has no heading #{anchor}.");
        var start = heading;
        for (var index = 0; index <= block; index++) start = text.IndexOf("```text\n", start, StringComparison.Ordinal) + 8;
        var code = text[start..text.IndexOf("\n```", start, StringComparison.Ordinal)];
        var read = CodeText.Read(code, Guid.NewGuid(), null, NodePlace.CpuUpdate);
        Require(!read.HasMistakes, $"{page}#{anchor}: " + string.Join("; ", read.Problems.Select(problem => problem.Message)));
        return code.Split('\n');
    }

    /// <summary>The width of each particle of the last <see cref="Play"/>.</summary>
    private static double[] Sizes = [];

    private static string Number(double value) => value.ToString("0.0###", CultureInfo.InvariantCulture);

    private static ((double X, double Y, double Z)[] Places, double Finished) Play(nint library, GraphSnapshot graph, string system, double seconds, int steps, double[]? camera = null)
    {
        GraphValidator.ValidateDocument(graph);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            if (camera is not null) Check(Export<SetProperty>("libera_spawnable_host_set_game_property")(host, GameIoSchema.CurrentCameraProperty, camera, 16));
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var finished = double.PositiveInfinity;
            for (var frame = 0; frame <= seconds * steps; ++frame)
            {
                Check(advance(host, frame / (double)steps, frame == 0 ? 0 : 1.0 / steps));
                Check(Export<RootFinished>("libera_spawnable_host_root_finished")(host, out var over));
                if (over != 0) finished = Math.Min(finished, frame / (double)steps);
            }
            var key = graph.Nodes.Single(node => node.Name == system && node.ChildGraph is not null).Id.ToByteArray(true);
            Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, key, out var alive));
            var places = new (double, double, double)[alive];
            Sizes = new double[alive];
            for (var index = 0u; index < alive; ++index)
            {
                Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, key, index, memory));
                places[index] = (CpuParticleSnapshotLayout.Lane(memory, 0), CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2));
                Sizes[index] = CpuParticleSnapshotLayout.Lane(memory, 7);
            }
            return (places, finished);
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Check(Export<Release>("libera_spawnable_host_release")(host));
        }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootFinished(ulong host, out uint finished);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
