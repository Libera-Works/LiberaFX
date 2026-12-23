using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// The sample ElementHits as it was until #368: one CPU system of 48 sparks for each element. The native tests, the engine tests and the
// timings in docs/site/emit-without-new-effects.md and docs/design play it as batch/ElementHits.lfxp, so their numbers stay comparable.
internal static class ElementHitsFixture
{
    private const string SignalValueTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000002";
    private const int SignalValueWorldPosition = 7;

    internal static GraphSnapshot Create()
    {
        var root = new Builder();
        (string Name, double[] Color)[] elements =
            [("Fire", [2.2, .7, .15, 1]), ("Ice", [.45, .85, 2.2, 1]), ("Thunder", [1.8, 1.8, .5, 1])];
        foreach (var (element, color) in elements)
        {
            var signal = root.Add("InputSignal", "Hit" + element, ("name", "string", "Hit" + element),
                ("valueType", SignalValueTypeEnum, SignalValueWorldPosition));
            var hit = new Builder();
            var position = hit.Add("SpawnInputVector3", "Hit position (captured)");
            var system = hit.System(false, 48, 0, .45, color, externalPosition: true, name: element + " sparks", size: .1);
            hit.Wire(position, system.Node, CpuParticleSchema.PortId(system.PositionInput!.Value));
            hit.Add("LifeTime", "Hit life", ("seconds", "float", .6));
            var group = root.AddChild("SpawnableGroup", element + " hit", hit.Graph);
            root.Wire(signal, group, "spawn", "then");
            root.Wire(signal, group, SpawnableGroupSchema.PortId(position), "value");
            // #262: each hit is anchored (LOD, sort, bounds) at its own position.
            var anchor = root.Add("Transform", element + " hit anchor");
            root.Wire(signal, anchor, "position", "value");
            root.Wire(anchor, group, InstanceMatrixLowering.PortId, "value");
        }
        return Place(root.Graph with { AutoDestroyWhenIdle = false }, ElementHitsName);
    }
}
