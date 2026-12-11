using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    // fluid3DPrograms of the GPU manifest (docs/design/fluid-3d.md), read as Core's readGpuPayload reads them:
    // camelCase settings with enum names; World force names are lowered to worldFieldIndices on the entry.
    internal static partial class LiberaFluid2DManifestValidation
    {
        private static readonly HashSet<string> Fluid3DKeys = new HashSet<string>(StringComparer.Ordinal)
        {
            "domainWidth", "domainHeight", "domainDepth", "maximumStep", "velocityDissipation", "densityDissipation", "buoyancy",
            "vorticity", "sourceX", "sourceY", "sourceZ", "sourceRadius", "sourceAmount", "sourceVelocityX", "sourceVelocityY",
            "sourceVelocityZ", "fuelBurnRate", "ignitionTemperature", "heatYield", "coolingRate", "sourceTemperature", "gravity",
            "initialWaterLevel", "maximumWaterSpeed", "colorR", "colorG", "colorB", "colorA", "absorption", "emission", "foam",
            "publishThreshold", "version", "model", "width", "height", "depth", "pressureIterations", "maximumSubsteps",
            "sourceEnabled", "marchSteps", "forces", "worldForces"
        };
        private static readonly string[] Fluid3DForceKinds =
            { "Acceleration", "Noise", "CurlNoise", "CellPosition", "Time", "Density", "Temperature", "Add", "Multiply", "Sine", "Smoothstep" };

        private static List<LiberaFxFluid3DManifestProgram> ReadFluid3DPrograms(Dictionary<string, object> root, HashSet<string> ids)
        {
            var programs = new List<LiberaFxFluid3DManifestProgram>();
            foreach (var item in OptionalArray(root, "fluid3DPrograms"))
            {
                var entry = Object(item, "Fluid 3D program");
                ValidateId(entry, ids);
                foreach (var key in entry.Keys)
                    if (key != "nodeId" && key != "settings" && key != "worldFieldIndices" && key != "fieldSource" && key != "fieldGrid")
                        throw new InvalidOperationException("Unknown Fluid 3D program property: " + key);
                var indices = new List<int>();
                foreach (var index in OptionalArray(entry, "worldFieldIndices"))
                {
                    if (!(index is double number) || number != Math.Truncate(number) || number < 0 || number > 255 || indices.Count == 4)
                        throw new InvalidOperationException("Invalid Fluid 3D World Field index.");
                    indices.Add((int)number);
                }
                var program = new LiberaFxFluid3DManifestProgram
                {
                    nodeId = CanonicalNodeId(entry),
                    settings = ReadFluid3DSettings(Object(Required(entry, "settings"), "Fluid 3D settings"), indices)
                };
                if (entry.TryGetValue("fieldSource", out var sourceValue))
                {
                    var source = Object(sourceValue, "Fluid 3D field source");
                    var tags = new List<string>();
                    foreach (var tag in OptionalArray(source, "tags"))
                        tags.Add(tag as string ?? throw new InvalidOperationException("Invalid Fluid 3D field source tag."));
                    if (source.Count != 3 || !(Required(source, "cell") is double cell) || !(Required(source, "slots") is double slots))
                        throw new InvalidOperationException("Invalid Fluid 3D field source.");
                    var payload = new LiberaGpuFieldSourcePayload { tags = tags.ToArray(), cell = cell, slots = slots };
                    payload.Validate();
                    if (payload.IsSource) program.fieldSource = payload;
                }
                if (entry.TryGetValue("fieldGrid", out var gridValue))
                {
                    var s = program.settings;
                    program.fluidField = LiberaFluidFieldGrid.Read(Object(gridValue, "Fluid Field grid"),
                        LiberaFluidFieldGrid.For3D(s.width, s.height, s.depth, s.domainWidth, s.domainHeight, s.domainDepth));
                }
                programs.Add(program);
            }
            return programs;
        }

        private static LiberaFluid3DSettings ReadFluid3DSettings(Dictionary<string, object> values, List<int> indices)
        {
            foreach (var key in values.Keys)
                if (!Fluid3DKeys.Contains(key)) throw new InvalidOperationException("Unknown Fluid 3D setting: " + key);
            int Integer(Dictionary<string, object> from, string name)
            {
                if (!(Required(from, name) is double value) || value != Math.Truncate(value) || value < 0 || value > 16777215)
                    throw new InvalidOperationException("Invalid Fluid 3D integer: " + name);
                return (int)value;
            }
            float Number(Dictionary<string, object> from, string name)
            {
                var count = 0;
                var value = OptionalFloat(from, name, float.NaN, ref count);
                if (count == 0) throw new InvalidOperationException("Missing Fluid 3D number: " + name);
                return value;
            }
            var model = Required(values, "model") as string;
            var settings = new LiberaFluid3DSettings
            {
                model = model == "Smoke" ? 0 : model == "Combustion" ? 1 : model == "Water" ? 2 : -1,
                width = Integer(values, "width"), height = Integer(values, "height"), depth = Integer(values, "depth"),
                pressureIterations = Integer(values, "pressureIterations"), maximumSubsteps = Integer(values, "maximumSubsteps"),
                marchSteps = Integer(values, "marchSteps"),
                sourceEnabled = Required(values, "sourceEnabled") as bool? ?? throw new InvalidOperationException("Invalid Fluid 3D sourceEnabled."),
                domainWidth = Number(values, "domainWidth"), domainHeight = Number(values, "domainHeight"), domainDepth = Number(values, "domainDepth"),
                maximumStep = Number(values, "maximumStep"), velocityDissipation = Number(values, "velocityDissipation"),
                densityDissipation = Number(values, "densityDissipation"), buoyancy = Number(values, "buoyancy"), vorticity = Number(values, "vorticity"),
                sourceX = Number(values, "sourceX"), sourceY = Number(values, "sourceY"), sourceZ = Number(values, "sourceZ"),
                sourceRadius = Number(values, "sourceRadius"), sourceAmount = Number(values, "sourceAmount"),
                sourceVelocityX = Number(values, "sourceVelocityX"), sourceVelocityY = Number(values, "sourceVelocityY"),
                sourceVelocityZ = Number(values, "sourceVelocityZ"), fuelBurnRate = Number(values, "fuelBurnRate"),
                ignitionTemperature = Number(values, "ignitionTemperature"), heatYield = Number(values, "heatYield"),
                coolingRate = Number(values, "coolingRate"), sourceTemperature = Number(values, "sourceTemperature"),
                gravity = Number(values, "gravity"), initialWaterLevel = Number(values, "initialWaterLevel"),
                maximumWaterSpeed = Number(values, "maximumWaterSpeed"), colorR = Number(values, "colorR"), colorG = Number(values, "colorG"),
                colorB = Number(values, "colorB"), colorA = Number(values, "colorA"), absorption = Number(values, "absorption"),
                emission = Number(values, "emission"), foam = Number(values, "foam"), publishThreshold = Number(values, "publishThreshold")
            };
            if (Integer(values, "version") != 1) throw new InvalidOperationException("Unsupported Fluid 3D settings version.");
            if (values.TryGetValue("forces", out var forceValue))
            {
                if (!(forceValue is List<object> list) || list.Count > 8) throw new InvalidOperationException("Invalid Fluid 3D force list.");
                var forces = new List<LiberaFluid3DForceNode>();
                var order = new List<Guid>();
                foreach (var forceItem in list)
                {
                    var force = Object(forceItem, "Fluid 3D cell-force node");
                    var references = (force.ContainsKey("inputA") ? 1 : 0) + (force.ContainsKey("inputB") ? 1 : 0);
                    if (force.Count != 11 + references || !(Required(force, "id") is string text) || !Guid.TryParse(text, out var id) ||
                        id == Guid.Empty || order.Contains(id))
                        throw new InvalidOperationException("Invalid Fluid 3D cell-force node.");
                    int Input(string name)
                    {
                        if (!force.TryGetValue(name, out var raw)) return 0;
                        if (!(raw is string reference) || !Guid.TryParse(reference, out var source) || !order.Contains(source))
                            throw new InvalidOperationException("Fluid 3D cell-force inputs must reference earlier nodes.");
                        return order.IndexOf(source) + 1;
                    }
                    forces.Add(new LiberaFluid3DForceNode
                    {
                        kind = System.Array.IndexOf(Fluid3DForceKinds, Required(force, "kind") as string),
                        inputA = Input("inputA"), inputB = Input("inputB"),
                        x = Number(force, "x"), y = Number(force, "y"), z = Number(force, "z"), strength = Number(force, "strength"),
                        frequency = Number(force, "frequency"), roughness = Number(force, "roughness"), animationSpeed = Number(force, "animationSpeed"),
                        seed = Integer(force, "seed"), octaves = Integer(force, "octaves")
                    });
                    order.Add(id);
                }
                settings.forces = forces.ToArray();
            }
            if (values.TryGetValue("worldForces", out var worldValue))
            {
                if (!(worldValue is List<object> list) || list.Count > 4 || list.Count != indices.Count)
                    throw new InvalidOperationException("Fluid 3D World forces need one Field index each.");
                var world = new List<LiberaFluid2DWorldForce>();
                foreach (var worldItem in list)
                {
                    var force = Object(worldItem, "Fluid 3D World force");
                    if (force.Count != 3 || !(Required(force, "field") is string field) || string.IsNullOrEmpty(field) ||
                        !(Required(force, "output") is string output) || output != "Force" && output != "Pull")
                        throw new InvalidOperationException("Invalid Fluid 3D World force.");
                    world.Add(new LiberaFluid2DWorldForce { fieldIndex = indices[world.Count], output = output == "Pull" ? 1 : 0, strength = Number(force, "strength") });
                }
                settings.worldForces = world.ToArray();
            }
            else if (indices.Count != 0)
                throw new InvalidOperationException("Fluid 3D World Field indices without World forces.");
            settings.Validate();
            return settings;
        }
    }
}
