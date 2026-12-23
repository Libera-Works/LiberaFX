using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Tests;

// #204 (docs/design/units.md#engine-definition): the engine definition (Editor/Assets/Engines/<engine>.json) is the one
// place an engine's space is written. These checks hold the built-in adapters' defaults to it, check the editor's
// validation and handedness against Core, and run an engine of its own (Z up, left-handed, centimetres) through
// Core's conversion and the editor's Engine Mesh preview.
internal static class EngineCoordinateTests
{
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeCoordinateBasis
    {
        public int AxisX, AxisY, AxisZ;
        public double UnitsPerMetre;
    }

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_coordinate_convert(ref NativeCoordinateBasis basis, uint kind, uint toHost,
        double[] source, uint width, [Out] double[] destination);

    private const uint Position = 0, Vector = 1, Normal = 3, Transform = 5, CanonicalDrawTransform = 6;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Engine coordinates: " + message);
    }

    public static void Run()
    {
        BuiltInDefinitions();
        AdapterDefaultsMatchDefinitions();
        Validation();
        HandednessMatchesCore();
        MeshBasisChoice();
        EngineOfItsOwn();
        Console.WriteLine("Engine coordinate tests passed.");
    }

    private static void BuiltInDefinitions()
    {
        static void Expect(string id, int[] axes, double units, string up, bool rightHanded)
        {
            var basis = EngineTargets.Require(id).Coordinates;
            Require(basis is not null && basis.SameAs(axes, units) && basis.Up == up && basis.RightHanded == rightHanded,
                $"{id}'s definition says {basis?.Describe()}, expected axes [{string.Join(", ", axes)}], {units}.");
        }
        Expect("Unity", [1, 2, 3], 1, "+Y", false);
        Expect("Unreal", [2, 3, 1], 100, "+Z", false);
        Expect("Godot", [1, 2, -3], 1, "+Y", true);
    }

    // The adapters keep their defaults in code (a game ships without the editor's files); a difference fails here.
    private static void AdapterDefaultsMatchDefinitions()
    {
        var root = RepositoryRoot();
        string Read(params string[] parts) => File.ReadAllText(Path.Combine([root, .. parts]));
        static int[] Axes(string text) => text.Split(',').Select(axis => int.Parse(axis.Trim(), CultureInfo.InvariantCulture)).ToArray();
        static double Units(string text) => double.Parse(text, CultureInfo.InvariantCulture);
        void Same(string engine, string where, int[] axes, double units) =>
            Require(EngineTargets.Require(engine).Coordinates!.SameAs(axes, units),
                $"{where} says axes [{string.Join(", ", axes)}], {units} for {engine}; its engine definition says " +
                EngineTargets.Require(engine).Coordinates!.Describe() + ".");

        // Core (Unreal, Godot and custom hosts start from these).
        var core = Read("Core", "include", "liberafx", "engine", "Math", "LbCoordinateBasis.h");
        var defaults = Regex.Match(core, @"std::array<int, 3> axes\{([-\d, ]+)\};\s*double unitsPerMetre = ([\d.]+);");
        Require(defaults.Success && Regex.IsMatch(core, @"static auto unity\(\) noexcept -> CoordinateBasis \{ return \{\}; \}"),
            "Core's CoordinateBasis::unity() is not the struct default any more; update this check.");
        Same("Unity", "Core CoordinateBasis::unity()", Axes(defaults.Groups[1].Value), Units(defaults.Groups[2].Value));
        foreach (var (engine, name) in new[] { ("Unreal", "unreal"), ("Godot", "godot") })
        {
            var match = Regex.Match(core, $@"static auto {name}\(\) noexcept -> CoordinateBasis \{{ return \{{\{{([-\d, ]+)\}}, ([\d.]+)\}}; \}}");
            Require(match.Success, $"Core's CoordinateBasis::{name}() was not found.");
            Same(engine, $"Core CoordinateBasis::{name}()", Axes(match.Groups[1].Value), Units(match.Groups[2].Value));
        }

        // Unity's managed mirror.
        var unity = Read("Plugins", "Unity", "Runtime", "Interop", "LiberaFxCoordinates.cs");
        foreach (var engine in new[] { "Unity", "Unreal", "Godot" })
        {
            var match = Regex.Match(unity, $@"public static CoordinateBasis {engine} => new CoordinateBasis \{{ axisX = (-?\d), axisY = (-?\d), axisZ = (-?\d), unitsPerMetre = ([\d.]+) \}};");
            Require(match.Success, $"Unity's CoordinateBasis.{engine} was not found.");
            Same(engine, $"Unity CoordinateBasis.{engine}",
                [int.Parse(match.Groups[1].Value), int.Parse(match.Groups[2].Value), int.Parse(match.Groups[3].Value)],
                Units(match.Groups[4].Value));
        }
        var component = Read("Plugins", "Unity", "Runtime", "Components", "LiberaFxEffect.cs");
        Require(component.Contains("private CoordinateBasis coordinateBasis = CoordinateBasis.Unity;", StringComparison.Ordinal),
            "Unity's spawnable component does not default to CoordinateBasis.Unity.");

        // Unreal's component properties.
        foreach (var header in new[] { "LiberaEffectComponent.h", "LiberaSpawnableComponent.h" })
        {
            var text = Read("Plugins", "Unreal", "LiberaRuntimeForUnreal", "Source", "LiberaRuntimeForUnreal",
                "Public", "Components", header);
            var axes = Regex.Match(text, @"FIntVector EffectAxes = FIntVector\(([-\d, ]+)\);");
            var units = Regex.Match(text, @"double HostUnitsPerMetre = ([\d.]+);");
            Require(axes.Success && units.Success, $"{header} has no EffectAxes / HostUnitsPerMetre default.");
            Same("Unreal", header, Axes(axes.Groups[1].Value), Units(units.Groups[1].Value));
        }

        // Godot's player and its editor resource adapter (the Engine Mesh it sends names its basis).
        var player = Read("Plugins", "Godot", "src", "Player", "LiberaFxGodotPlayer.h");
        Require(player.Contains("CoordinateBasis coordinateBasis_ = CoordinateBasis::godot();", StringComparison.Ordinal),
            "Godot's player does not default to CoordinateBasis::godot().");
        var adapter = Read("Plugins", "Godot", "liberafx_resource_adapter.gd");
        var godotAxes = Regex.Match(adapter, @"reply\[""axes""\] = \[([-\d, ]+)\]");
        var godotUnits = Regex.Match(adapter, @"reply\[""unitsPerMetre""\] = ([\d.]+)");
        Require(godotAxes.Success && godotUnits.Success, "Godot's resource adapter does not name its mesh basis.");
        Same("Godot", "liberafx_resource_adapter.gd", Axes(godotAxes.Groups[1].Value), Units(godotUnits.Groups[1].Value));
    }

    private static void Validation()
    {
        static bool Rejected(string coordinates)
        {
            try
            {
                using var stream = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(
                    $$"""{ "id": "Odd", "displayName": "Odd", "fileSuffix": "odd", "bindingFormat": "odd.v1", "renderers": [ { "id": "main", "name": "Main", "engineName": "main", "featureLevel": 3 } ]{{coordinates}} }"""));
                _ = EngineTargets.Read(stream);
                return false;
            }
            catch (InvalidDataException) { return true; }
        }
        Require(Rejected(""), "A definition without coordinates was accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 1, 3], "unitsPerMetre": 1 }"""), "A repeated axis was accepted.");
        Require(Rejected(""", "coordinates": { "axes": [0, 2, 3], "unitsPerMetre": 1 }"""), "Axis 0 was accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 2, 4], "unitsPerMetre": 1 }"""), "Axis 4 was accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 2], "unitsPerMetre": 1 }"""), "Two axes were accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 0 }"""), "Zero units were accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": -1 }"""), "Negative units were accepted.");
        Require(Rejected(""", "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 1e10 }"""), "Units beyond Core's range were accepted.");
        Require(!Rejected(""", "coordinates": { "axes": [-1, 3, 2], "unitsPerMetre": 0.01 }"""), "A valid basis was rejected.");
    }

    // The editor's handedness is the sign of Core's draw transform: a mirroring basis flips its determinant.
    private static void HandednessMatchesCore()
    {
        var identity = new double[] { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        foreach (var signs in new[] { (1, 1, 1), (1, 1, -1), (1, -1, 1), (-1, 1, 1), (-1, -1, -1) })
            foreach (var order in new[] { new[] { 1, 2, 3 }, [1, 3, 2], [2, 1, 3], [2, 3, 1], [3, 1, 2], [3, 2, 1] })
            {
                var basis = new EngineCoordinates([order[0] * signs.Item1, order[1] * signs.Item2, order[2] * signs.Item3], 2);
                var matrix = Convert(basis, CanonicalDrawTransform, true, identity);
                var determinant =
                    matrix[0] * (matrix[5] * matrix[10] - matrix[6] * matrix[9]) -
                    matrix[1] * (matrix[4] * matrix[10] - matrix[6] * matrix[8]) +
                    matrix[2] * (matrix[4] * matrix[9] - matrix[5] * matrix[8]);
                Require(Math.Sign(determinant) == basis.Orientation,
                    $"{basis.Describe()}: Core's determinant {determinant} disagrees with the editor's handedness.");
            }
    }

    private static void MeshBasisChoice()
    {
        var unreal = EngineTargets.Require("Unreal").Coordinates;
        var chosen = EngineMeshPreviews.ChooseBasis("Unreal", unreal, null, null, out var warning);
        Require(chosen == unreal && warning is null, "A mesh naming no basis did not use the engine definition.");
        chosen = EngineMeshPreviews.ChooseBasis("Unreal", unreal, [2, 3, 1], 100, out warning);
        Require(chosen.SameAs([2, 3, 1], 100) && warning is null, "A mesh in the defined basis warned.");
        chosen = EngineMeshPreviews.ChooseBasis("Unreal", unreal, [1, 3, -2], 100, out warning);
        Require(chosen.SameAs([1, 3, -2], 100) && warning is { Engine: "Unreal" } &&
            warning.Sent.Contains("[1, 3, -2]", StringComparison.Ordinal) && warning.Defined.Contains("[2, 3, 1]", StringComparison.Ordinal),
            "A mesh in another basis than the definition was not converted with its own basis and a warning.");
        var threw = false;
        try { _ = EngineMeshPreviews.ChooseBasis("Unreal", unreal, [2, 3, 1], null, out _); }
        catch (InvalidDataException) { threw = true; }
        Require(threw, "A mesh naming only its axes was accepted.");
        threw = false;
        try { _ = EngineMeshPreviews.ChooseBasis("Nobody", null, null, null, out _); }
        catch (InvalidDataException) { threw = true; }
        Require(threw, "A mesh of an engine without a definition or a named basis was accepted.");
    }

    // An engine of its own: Z up, left-handed, centimetres (effect X -> +X, up -> +Z, forward -> -Y), declared only in
    // its engine definition.
    private static void EngineOfItsOwn()
    {
        using var stream = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(
            """{ "id": "ZUp", "displayName": "Z Up", "fileSuffix": "zup", "bindingFormat": "zup.v1", "coordinates": { "axes": [1, 3, -2], "unitsPerMetre": 100 }, "renderers": [ { "id": "main", "name": "Main", "engineName": "main", "featureLevel": 3 } ] }"""));
        var basis = EngineTargets.Read(stream).Coordinates!;
        Require(basis is { Up: "+Z", RightHanded: false }, $"Z up left-handed was described as {basis.Describe()}.");

        // #161: a cone along effect up points up in the engine; forward is -Y; one metre is 100 units.
        var tip = Convert(basis, Position, true, [0, 1, 0]);
        Require(Same(tip, [0, 0, 100]), $"The cone tip landed at ({string.Join(", ", tip)}), not (0, 0, 100).");
        var forward = Convert(basis, Vector, true, [0, 0, 2]);
        Require(Same(forward, [0, -200, 0]), "Forward 2 m is not -200 on Y.");
        var normal = Convert(basis, Normal, true, [0, 1, 0]);
        Require(Same(normal, [0, 0, 1]), "A normal was scaled or turned the wrong way.");

        // Points and model matrices go to the engine and come back unchanged.
        var point = new double[] { 1.25, -3.5, 7.75 };
        Require(Same(Convert(basis, Position, false, Convert(basis, Position, true, point)), point), "A point did not round-trip.");
        var model = Model(0.7, [2, -1, 3], 1.5);
        Require(Same(Convert(basis, Transform, false, Convert(basis, Transform, true, model)), model), "A model matrix did not round-trip.");
        var hostModel = Convert(basis, Transform, true, model);
        Require(Same([hostModel[3], hostModel[7], hostModel[11]], [200, -300, -100]),
            "The model matrix's translation did not move to the engine's axes and units.");

        // #162: the editor's Engine Mesh preview reads the engine's data with the same basis.
        var mesh = EngineMeshPreviews.Convert("zup:/Cone", basis.Axes, basis.UnitsPerMetre,
            positions: [0, 0, 0, 0, 0, 100, 50, 0, 0], normals: [0, 0, 1, 0, 0, 1, 0, 0, 1], indices: [0, 1, 2], sourceTriangles: 1);
        Require(SameF([mesh.Vertices[18], mesh.Vertices[19], mesh.Vertices[20]], [0, 1, 0]) &&
            SameF([mesh.Vertices[36], mesh.Vertices[37], mesh.Vertices[38]], [0.5, 0, 0]) &&
            SameF([mesh.Vertices[3], mesh.Vertices[4], mesh.Vertices[5]], [0, 1, 0]),
            "The editor's Engine Mesh preview did not bring the Z up engine's cone to effect space.");
    }

    // Row-major, column-vector: a turn about Y, a uniform scale and a translation (metres).
    private static double[] Model(double angle, double[] translation, double scale)
    {
        double c = Math.Cos(angle) * scale, s = Math.Sin(angle) * scale;
        return [c, 0, s, translation[0], 0, scale, 0, translation[1], -s, 0, c, translation[2], 0, 0, 0, 1];
    }

    private static double[] Convert(EngineCoordinates basis, uint kind, bool toHost, double[] source)
    {
        var native = new NativeCoordinateBasis { AxisX = basis.Axes[0], AxisY = basis.Axes[1], AxisZ = basis.Axes[2], UnitsPerMetre = basis.UnitsPerMetre };
        var destination = new double[source.Length];
        var result = libera_coordinate_convert(ref native, kind, toHost ? 1u : 0u, source, (uint)source.Length, destination);
        Require(result == 0, $"libera_coordinate_convert failed ({result}) for {basis.Describe()}.");
        return destination;
    }

    private static bool Same(IReadOnlyList<double> actual, IReadOnlyList<double> expected) =>
        actual.Count == expected.Count && actual.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-6);

    private static bool SameF(IReadOnlyList<float> actual, IReadOnlyList<double> expected) =>
        actual.Count == expected.Count && actual.Zip(expected).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5);

    private static string RepositoryRoot()
    {
        for (var directory = new DirectoryInfo(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        for (var directory = new DirectoryInfo(Environment.CurrentDirectory); directory is not null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new DirectoryNotFoundException("The repository root (LiberaFx.slnx) was not found.");
    }
}
