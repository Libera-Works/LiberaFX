using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Fluid 3D (docs/design/fluid-3d.md): settings, pass plan, stepping, the constant / node
// layouts, and the fixture the native contract test (Core/tests/Gpu/Fluid3DContractTests.cpp)
// compares against LbFluid3D.h.
public static class Fluid3DTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Throws(Action action, string message)
    {
        try { action(); }
        catch (ArgumentException) { return; }
        catch (System.Text.Json.JsonException) { return; }
        throw new InvalidOperationException(message);
    }

    // The settings both sides of the contract fixture build (native: makeContractSettings).
    public static Fluid3DSettings ContractSettings()
    {
        var noise = new Guid("00000000-0000-0000-0000-000000000001");
        var position = new Guid("00000000-0000-0000-0000-000000000002");
        var curl = new Guid("00000000-0000-0000-0000-000000000003");
        return new Fluid3DSettings
        {
            Model = Fluid3DModel.Combustion, Width = 24, Height = 40, Depth = 16, PressureIterations = 39,
            Vorticity = 2.5f,
            Forces =
            [
                new Fluid3DForceNode { Id = position, Kind = Fluid2DForceKind.CellPosition },
                new Fluid3DForceNode { Id = curl, InputA = position, Kind = Fluid2DForceKind.CurlNoise, Strength = 3, Frequency = 2, Seed = 7, Octaves = 2 },
                new Fluid3DForceNode { Id = noise, Kind = Fluid2DForceKind.Acceleration, X = 1, Y = -2, Z = .5f }
            ]
        };
    }

    // #475: what is the same setting has the same name in both fluids; only a unit or a range in brackets may differ.
    internal static void SameNames()
    {
        using var plane = System.Text.Json.JsonDocument.Parse(Avalonia.Platform.AssetLoader.Open(new Uri("avares://LiberaFx/Assets/Translations/Fluid.en.json")));
        using var volume = System.Text.Json.JsonDocument.Parse(Avalonia.Platform.AssetLoader.Open(new Uri("avares://LiberaFx/Assets/Translations/Fluid3D.en.json")));
        string Name(System.Text.Json.JsonDocument file, string key) => file.RootElement.GetProperty(key).GetString()!.Split(" (")[0];
        foreach (var setting in (string[])["Model.Combustion", "Width", "Height", "DomainWidth", "DomainHeight", "PressureIterations", "MaximumStep", "MaximumSubsteps",
                     "VelocityDissipation", "DensityDissipation", "Buoyancy", "Vorticity", "Gravity", "MaximumWaterSpeed", "FuelBurnRate", "IgnitionTemperature", "HeatYield",
                     "CoolingRate", "SourceTemperature", "SourceX", "SourceY", "SourceRadius", "SourceVelocityX", "SourceVelocityY", "ColorR", "ColorG", "ColorB", "ColorA", "ExposureCompensation"])
            if (Name(plane, "Fluid." + setting) != Name(volume, "Fluid3D." + setting))
                throw new InvalidOperationException($"'{Name(plane, "Fluid." + setting)}' of Fluid 2D is '{Name(volume, "Fluid3D." + setting)}' of Fluid 3D.");
        if (Name(plane, "Fluid.SourceDensity") != Name(volume, "Fluid3D.SourceAmount") || !Name(plane, "Fluid.Model.Smoke").StartsWith("Smoke", StringComparison.Ordinal))
            throw new InvalidOperationException("The amount of the source, and the smoke preset of Fluid 2D.");
    }

    public static void Run()
    {
        // Presets are valid and round-trip.
        foreach (var model in Enum.GetValues<Fluid3DModel>())
        {
            var preset = Fluid3DPresets.Create(model);
            var json = Fluid3DCompiler.Serialize(preset);
            Require(Fluid3DCompiler.Parse(json) with { Forces = null } == preset with { Forces = null },
                $"{model} preset round-trips.");
            Require(Fluid3DPresets.RendererMaterial(model).StartsWith("builtin:fluid3d-", StringComparison.Ordinal), "Preset material.");
        }
        var settings = ContractSettings();
        Require(Fluid3DCompiler.Parse(Fluid3DCompiler.Serialize(settings)).Forces!.Count == 3, "Force graph round-trips.");

        // Validation.
        Throws(() => Fluid3DCompiler.Validate(settings with { Width = 7 }), "Too few cells.");
        // At most 256 MiB at 144 bytes per cell: 1,864,135 cells.
        Throws(() => Fluid3DCompiler.Validate(settings with { Width = 128, Height = 128, Depth = 128 }), "Too many cells.");
        Fluid3DCompiler.Validate(settings with { Width = 256, Height = 128, Depth = 56 });
        Require(Fluid3DCompiler.OwnedBytes(settings with { Width = 256, Height = 128, Depth = 56 }) <= 256UL * 1024 * 1024,
            "The largest valid fluid fits the 256 MiB budget.");
        Throws(() => Fluid3DCompiler.Validate(settings with { Vorticity = float.NaN }), "NaN vorticity.");
        Throws(() => Fluid3DCompiler.Validate(settings with { SourceZ = 1.5f }), "Source outside the domain.");
        Throws(() => Fluid3DCompiler.Validate(settings with
        {
            Forces = [new Fluid3DForceNode { Id = Guid.NewGuid(), InputA = Guid.NewGuid() }]
        }), "Force input must be an earlier node.");
        Throws(() => Fluid3DCompiler.Validate(settings with { ExposureCompensation = 1.01f }), "More than all of the exposure taken out.");
        // Following the exposure (0) is not written; another value is.
        Require(!Fluid3DCompiler.Serialize(settings).Contains("exposureCompensation", StringComparison.Ordinal) &&
                Fluid3DCompiler.Parse(Fluid3DCompiler.Serialize(settings with { ExposureCompensation = .75f })).ExposureCompensation == .75f,
            "The exposure compensation round-trips.");
        Light(settings);
        var puff = settings with { SourceSeconds = .1f };
        Require(!Fluid3DCompiler.Serialize(settings).Contains("sourceSeconds", StringComparison.Ordinal) &&
            Fluid3DCompiler.Parse(Fluid3DCompiler.Serialize(puff)).SourceSeconds == .1f &&
            Fluid3DCompiler.Constants(puff, .01f, 5.0 / 60)[11] == 1 && Fluid3DCompiler.Constants(puff, .01f, 6.0 / 60)[11] == 0 &&
            Fluid3DCompiler.Constants(settings, .01f, 1000)[11] == 1, "The source stops after its seconds, and without them never.");
        Throws(() => Fluid3DCompiler.Parse("{\"model\":\"Smoke\",\"MODEL\":\"Water\"}"), "Duplicate property.");
        Throws(() => Fluid3DCompiler.Parse("{\"unknown\":1}"), "Unknown property.");

        // Plan: no pass reads what it writes; odd Jacobi counts project from the scratch pressure.
        var plan = Fluid3DCompiler.Step(settings);
        foreach (var pass in plan)
            Require(pass.Read0 is null || pass.Read0 != pass.Write0 && pass.Read0 != pass.Write1, $"{pass.Pass} aliases Read0.");
        foreach (var pass in plan)
            Require(pass.Read1 is null || pass.Read1 != pass.Write0 && pass.Read1 != pass.Write1, $"{pass.Pass} aliases Read1.");
        Require(plan.Count(p => p.Pass == Fluid3DPass.Jacobi) == 39, "Smoke and fire run the authored Jacobi count.");
        Require(plan.Single(p => p.Pass == Fluid3DPass.ProjectVelocity).Read1 == Fluid3DField.PressureScratch, "Odd projection ping-pong.");
        Require(plan.Any(p => p.Pass == Fluid3DPass.Clear) && plan[^1].Pass == Fluid3DPass.Output, "Clear before Jacobi, Output last.");
        var water = settings with { Model = Fluid3DModel.Water };
        var waterPlan = Fluid3DCompiler.Step(water);
        Require(waterPlan.Count(p => p.Pass == Fluid3DPass.Jacobi) == 40 && waterPlan.All(p => p.Pass != Fluid3DPass.Clear) &&
            waterPlan.Single(p => p.Pass == Fluid3DPass.ProjectVelocity).Read1 == Fluid3DField.Pressure,
            "Water warm-starts: an even Jacobi count ending in Pressure, no Clear.");
        // #484: water moves as amounts, in the passes that LbFluid3D.h plans.
        Require(waterPlan.Select(p => p.Pass).SkipWhile(p => p != Fluid3DPass.ProjectVelocity).SequenceEqual([Fluid3DPass.ProjectVelocity, Fluid3DPass.WaterSides,
            Fluid3DPass.MoveWater, Fluid3DPass.WaterNormal, Fluid3DPass.SharpenWater, Fluid3DPass.Publish, Fluid3DPass.Output]) &&
            waterPlan.All(p => (p.Read0 is null || p.Read0 != p.Write0) && (p.Read1 is null || p.Read1 != p.Write0)), "The passes of water.");

        // Resources: nine float4 buffers of every cell.
        var resources = Fluid3DCompiler.Resources(settings);
        Require(resources.Count == 8 && resources.Sum(r => (long)r.Bytes) == 24L * 40 * 16 * 144 &&
            resources.Single(r => r.Id == "Published").Bytes == 24ul * 40 * 16 * 32, "Seven float4 cell buffers and the two-vector Published buffer.");
        Require(Fluid3DCompiler.OwnedBytes(Fluid3DPresets.Create(Fluid3DModel.Smoke)) == 64ul * 64 * 64 * 144, "144 bytes per cell.");

        // Stepping.
        Require(Fluid3DCompiler.Frame(settings, 0).Substeps == 0, "Zero delta does nothing.");
        var frame = Fluid3DCompiler.Frame(settings, 2);
        Require(frame.Substeps == settings.MaximumSubsteps && frame.StepDelta <= settings.MaximumStep &&
            Math.Abs(frame.DiscardedDelta + frame.StepDelta * frame.Substeps - 2) < 1e-6, "Frame budget.");
        var waterStep = Fluid3DCompiler.MaximumStableStep(Fluid3DPresets.Create(Fluid3DModel.Water));
        Require(waterStep < 1.0 / 60 && waterStep * 4 * (64 + 64 + 64) <= .4 + 1e-9, "Water CFL bound.");
        // #477, as Fluid3DContractTests.cpp: over the budget the steps get longer before time is lost.
        var pool = Fluid3DPresets.Create(Fluid3DModel.Water, 32);
        Require(Fluid3DCompiler.Frame(pool, 1.0 / 30) is { Substeps: 16, DiscardedDelta: 0 }, "Water at 30 frames per second loses time.");
        Require(Math.Abs(Fluid3DCompiler.Frame(pool, 1).DiscardedDelta - (1 - 16.0 / 128)) < 1e-6, "A hitch still has a budget.");
        // The flat water, as Fluid2DContractTests.cpp.
        foreach (var flat in new[] { Fluid2DPresets.Create(Fluid2DModel.FreeSurface), Fluid2DPresets.Create(Fluid2DModel.ShallowWater, 256, 256) })
            Require(Fluid2DCompiler.Frame(flat, 1.0 / 30) is { Substeps: 32, DiscardedDelta: 0 } && Fluid2DCompiler.Frame(flat, 1).DiscardedDelta > .9,
                flat.Model + " at 30 frames per second loses time.");

        // Layouts.
        var constants = Fluid3DCompiler.Constants(settings with { FillAmount = 3, FillErosion = .5f }, .01f, 5, pushedBy: 6, filledBy: 2);
        Require(constants.Length == Fluid3DCompiler.ConstantFloats, "Constant count.");
        Require(constants[0] == 24 && constants[2] == 16 && constants[3] == .01f && constants[7] == 2.5f && constants[20] == 1 &&
            constants[32] == 5 && constants[33] == 3 && constants[34] == 7 && constants[36] == 3 && constants[37] == 3 && constants[38] == .5f && constants[39] == .2f &&
            constants[40] == 1 && constants[45] == 1,
            "Constant lanes.");
        var nodes = Fluid3DCompiler.Nodes(settings);
        Require(nodes.Length == Fluid3DCompiler.NodeVectors * 4, "Node buffer size.");
        Require(nodes[0] == 3 && nodes[11] == 0, "Cell position node feeds curl and is not an output.");
        Require(nodes[16] == 2 && nodes[25] == 1 && nodes[27] == 1 && nodes[28] == 3, "Curl reads node 1 and is an output.");
        Require(nodes[32] == 0 && nodes[33] == 1 && nodes[34] == -2 && nodes[35] == .5f && nodes[43] == 1, "Constant acceleration.");
        Console.WriteLine("Fluid 3D settings, plan, stepping and layouts passed.");
    }

    // The light on smoke and fire (#349, docs/design/fluid-3d-light.md): absent it is not written, so older files keep their bytes.
    private static void Light(Fluid3DSettings settings)
    {
        Require(!Fluid3DCompiler.Serialize(settings).Contains("light", StringComparison.OrdinalIgnoreCase) && !Fluid3DCompiler.Lit(settings) &&
            Fluid3DCompiler.LightResources(settings).Count == 0, "A fluid without a light has no light entry and no light grid.");
        var light = new Fluid3DLight { Source = Fluid3DLightSource.Scene, ShadowB = .2f, Detail = Fluid3DLightDetail.Coarse, EffectLights = false };
        Require(Fluid3DCompiler.Parse(Fluid3DCompiler.Serialize(settings with { Light = light })).Light == light, "The light round-trips.");
        Require(new Fluid3DLight().EffectLights, "The lights of Light Renderers light a lit fluid from the start.");
        foreach (var (wrong, why) in new[]
        {
            (light with { ShadowStrength = 4.1f }, "Shadow strength above 4."), (light with { ShadowR = 1.1f }, "A shadow brighter than the light."),
            (light with { DirectionX = 0, DirectionY = 0, DirectionZ = 0 }, "A light from nowhere."), (light with { Through = float.NaN }, "NaN."),
            (light with { Source = (Fluid3DLightSource)3 }, "An unknown light.")
        }) Throws(() => Fluid3DCompiler.Validate(settings with { Light = wrong }), why);
        var smoke = Fluid3DPresets.Create(Fluid3DModel.Smoke) with { Light = new Fluid3DLight { Source = Fluid3DLightSource.Scene } };
        Require(Fluid3DCompiler.LightResources(smoke).Single() is { Width: 32, Height: 32, Depth: 32, Bytes: 256 * 1024 }, "Smoke of 64 cells: 32 cells of light, 256 KiB.");
        Require(Fluid3DCompiler.LightResources(smoke with { Model = Fluid3DModel.Combustion }).Sum(item => (long)item.Bytes) == 512 * 1024, "A fire adds the embers.");
        Require(!Fluid3DCompiler.Lit(smoke with { Model = Fluid3DModel.Water }) &&
            !Fluid3DCompiler.Lit(smoke with { Light = new Fluid3DLight() }), "Water and a light that is switched off are not lit.");
        foreach (var size in new uint[] { 8, 9, 100, 122, 256 })
        {
            var (x, y, z) = Fluid3DCompiler.LightCells(smoke with { Width = size });
            Require(Math.Max(x, Math.Max(y, z)) <= 64 && x * y * z <= 32768, "The light grid stays inside its limit.");
        }
    }

    /// <summary>Writes fluid3d-contract.bin for liberafx_fluid3d_contract_tests.</summary>
    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        var settings = ContractSettings();
        using var stream = File.Create(Path.Combine(directory, "fluid3d-contract.bin"));
        using var writer = new BinaryWriter(stream);
        writer.Write(settings.Width); writer.Write(settings.Height); writer.Write(settings.Depth); writer.Write(settings.PressureIterations);
        foreach (var value in Fluid3DCompiler.Constants(settings, settings.MaximumStep, pushedBy: 6)) writer.Write(value);
        foreach (var value in Fluid3DCompiler.Nodes(settings)) writer.Write(value);
        var plan = Fluid3DCompiler.Step(settings);
        writer.Write((uint)plan.Count);
        foreach (var pass in plan)
        {
            writer.Write((uint)pass.Pass);
            foreach (var field in new[] { pass.Read0, pass.Read1, pass.Write0, pass.Write1 }) writer.Write(field is { } f ? (int)f : -1);
        }
        Console.WriteLine("Wrote the Fluid 3D contract fixture.");
    }
}
