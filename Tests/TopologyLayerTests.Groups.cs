using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

public static partial class TopologyLayerTests
{
    // #524: Min Distance and Group of the rules that look for neighbours: what reaches the CPU ribbon and the GPU program, and what is refused.
    private static void VerifyGroups()
    {
        static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        foreach (var kind in new[] { TopologyLayer.SpatialKind, TopologyLayer.ShortestPathKind, TopologyLayer.PropagationKind })
        {
            GraphNodeSnapshot Rule(params NodeParameterSnapshot[] more) => Node(kind, [Number("radius", 3), .. more]);
            GraphSnapshot Cpu(params NodeParameterSnapshot[] more) => ParticleAttributeFixtures.With(Particles(Rule(more)), ("Heat", "Color"), ("Side", "Float"));
            GraphSnapshot Gpu(params NodeParameterSnapshot[] more) => GpuParticles(Rule(more), of: new GraphSnapshot([RenderParticleCustomTests.Gpu()], []));
            JsonElement CpuTopology(params NodeParameterSnapshot[] more) => RibbonNode(Cpu(more)).GetProperty("ribbon").GetProperty("topology");
            JsonElement GpuDraw(params NodeParameterSnapshot[] more) => GpuTopologyDraws(Gpu(more), out _).EnumerateArray().Single();
            void Refused(GraphSnapshot graph, string part) => Reject(() => EffectBinary.Compile(RibbonTestGraphs.Direct(graph)), part);

            // Without a Group the package says nothing of one.
            foreach (var plain in new[] { CpuTopology(Number("minDistance", .5)), GpuDraw(Number("minDistance", .5)) })
                Require(plain.GetProperty("minDistance").GetDouble() == .5 && !plain.TryGetProperty("joinGroup", out _) && !plain.TryGetProperty("joinSlot", out _),
                    $"{kind}: the Min Distance reaches the engine alone: {plain}");

            // On the CPU the group is a custom channel of the particles, on the GPU a word of their named rows with its type.
            var slot = ParticleAttributeSchema.Layout([new("Heat", "Color"), new("Side", "Float")]).Places["Side"].Slot;
            foreach (var (join, mode) in new[] { ("", 1), ("other", 1), ("same", 2) })
            {
                NodeParameterSnapshot[] Of(string name) => [Text(TopologyLayer.GroupParameter, name), .. join.Length == 0 ? Array.Empty<NodeParameterSnapshot>() : [Text("joinGroup", join)]];
                var topology = CpuTopology(Of("Side"));
                Require(topology.GetProperty("joinGroup").GetInt32() == mode && topology.GetProperty("joinSlot").GetInt32() == slot, $"{kind} {join}: the CPU ribbon compares Side: {topology}");
                foreach (var (name, type) in new[] { ("Glow", GpuType.Float), ("Count", GpuType.Int), ("Hot", GpuType.Bool) })
                {
                    var words = GpuStoredAttributes.Of(RenderParticleCustomTests.State().Program).Named;
                    var draw = GpuDraw(Of(name));
                    Require(draw.GetProperty("joinGroup").GetInt32() == mode && draw.GetProperty("joinSlot").GetInt32() == (int)GpuParticleLayout.NamedSlot + words[name].Word &&
                        (draw.TryGetProperty("joinType", out var stored) ? stored.GetInt32() : 0) == (int)type, $"{kind} {join}: the GPU ribbon compares {name}: {draw}");
                    Require(!draw.TryGetProperty("pointValues", out _), "The strips do not carry the group.");
                }
            }

            // The list on the card has the attributes with one number of the particles that flow into the rule.
            foreach (var (graph, names) in new[] { (Cpu(), new[] { "Side" }), (Gpu(), ["Glow", "Hot", "Count"]) })
                Require(TopologyLayer.GroupAttributes(graph, GraphLayers.Find(graph, GraphLayer.Topology)!.ChildGraph!.Nodes.Single(node => node.Kind == kind).Id).SequenceEqual(names),
                    $"{kind}: the card offers {string.Join(", ", names)}");

            Refused(Cpu(Text(TopologyLayer.GroupParameter, "Gone")), "takes 'Gone' as its Group");
            Refused(Cpu(Text(TopologyLayer.GroupParameter, "Heat")), "It has: Side.");   // four numbers are no group
            Refused(Gpu(Text(TopologyLayer.GroupParameter, "Gone")), "It has: Glow, Hot, Count.");
            Refused(Gpu(Text(TopologyLayer.GroupParameter, "Heat")), "takes 'Heat' as its Group");
            Refused(Cpu(Text(TopologyLayer.GroupParameter, "Side"), Text("joinGroup", "both")), "not 'both'");
            foreach (var wrong in new[] { 3.0, 4, -1 })
                Refused(Cpu(Number("minDistance", wrong)), "less than its Neighbour radius");
        }
        Console.WriteLine("Topology Min Distance and Group passed.");
    }
}
