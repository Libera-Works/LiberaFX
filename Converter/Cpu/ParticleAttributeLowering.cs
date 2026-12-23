using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359: the custom attributes of CPU particles, from names to places (docs/design/particle-attributes.md). After it the graph has
/// only numbered Float channels: the pins "custom0", "custom1", ... of the stage cards, CpuParticleCustomRead and CpuParticleCustomWrite,
/// slot numbers in Render Graphs, and "Custom" material links. Everything behind it, and the engines, knows nothing of names.
/// </summary>
public static class ParticleAttributeLowering
{
    private const string Lowered = "attributesLowered"; // on a particle card, only in a compiled graph

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Concerns(graph, false)) return graph;
        graph = GroupExposedItems.Materialize(graph); // a group's own values go to its cards while the cards are there
        return new Pass(graph).Visit(graph, null, []);
    }

    /// <summary>The custom channels the attributes of a CPU particle take, at most over every particle in the graph.</summary>
    internal static int Channels(GraphNodeSnapshot particle) => ParticleAttributeSchema.Layout(ParticleAttributeSchema.Read(particle.Parameters)).Count;

    private static bool Concerns(GraphSnapshot graph, bool inside) => graph.Nodes.Any(node =>
    {
        if (IsLowered(node)) return false;
        var particle = CpuParticleSchema.IsContainer(node.Kind);
        return particle && ParticleAttributeSchema.Read(node.Parameters).Count > 0 || ParticleAttributeSchema.IsUse(node.Kind) || inside && IsNumberedCard(node.Kind) ||
            RenderParticleCustomSchema.Is(node.Kind) || inside && ParticleAttributeSchema.IsStageCard(node.Kind) && node.Parameters is { Count: > 0 } ||
            inside && ParticleMaterialBindings.ReadAll(node.Parameters).Count > 0 || node.ChildGraph is { } child && Concerns(child, inside || particle);
    });

    private static bool IsLowered(GraphNodeSnapshot node) => node.Parameters?.Any(parameter => parameter.Id == Lowered) == true;
    private static bool IsNumberedCard(GraphNodeKind kind) => CpuParticleSchema.Name(kind) is "CpuParticleCustomRead" or "CpuParticleCustomWrite";

    private sealed record Particle(string Name, IReadOnlyDictionary<string, (string Type, int Slot)> Places, int Count, ParticleMaterialCustomSource[] Sources);

    private sealed class Pass(GraphSnapshot root)
    {
        private Dictionary<Guid, GraphSnapshot>? _around;

        public GraphSnapshot Visit(GraphSnapshot graph, Particle? particle, IReadOnlyList<Guid> path)
        {
            var nodes = new List<GraphNodeSnapshot>();
            var edges = graph.Connections.ToList();
            foreach (var node in graph.Nodes)
            {
                InvalidDataException Error(string message) =>
                    NodeAvailability.NodeError($"{message} Node {node.Id:D} in '{NodeAvailability.OwnerNames(root, path)}'.", node.Id, path);
                if (IsLowered(node)) nodes.Add(node);
                else if (CpuParticleSchema.IsContainer(node.Kind)) nodes.Add(Container(node, path, Error));
                else if (IsNumberedCard(node.Kind) && particle is not null) throw Error($"'{node.Name}' has the number of a custom attribute. " + RenderParticleCustomSchema.OldNumber);
                else if (ParticleAttributeSchema.IsStageCard(node.Kind)) nodes.Add(StageCard(node, particle, nodes, edges, Error));
                else if (ParticleAttributeSchema.IsUse(node.Kind)) Use(node, particle, nodes, edges, Error);
                else if (RenderParticleCustomSchema.Is(node.Kind) && NodeAvailability.PlaceOf(root, path) != NodePlace.GpuRender) RenderRead(node, particle, nodes, edges, Error);
                else nodes.Add(node.ChildGraph is { } child ? node with { ChildGraph = Visit(child, particle, [.. path, node.Id]) } : node);
            }
            return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        }

        private GraphNodeSnapshot Container(GraphNodeSnapshot node, IReadOnlyList<Guid> path, Func<string, InvalidDataException> error)
        {
            var attributes = ParticleAttributeSchema.Read(node.Parameters);
            if (ParticleAttributeSchema.Problem(attributes) is { } problem) throw error(problem);
            var (places, count) = ParticleAttributeSchema.Layout(attributes);
            var particle = new Particle(node.Name, places, count, ParticleMaterialBindings.CpuSources(node.Parameters));
            var child = node.ChildGraph is null ? null : Visit(node.ChildGraph, particle, [.. path, node.Id]);
            if (child is not null)
                child = child with { Nodes = child.Nodes.Select(card => IsCpuRenderer(card.Kind) ? Links(card, node, particle) : card).ToArray() };
            return node with { ChildGraph = child, Parameters = [.. node.Parameters ?? [], new(Lowered, "bool", JsonSerializer.SerializeToElement(true))] };
        }

        private static bool IsCpuRenderer(GraphNodeKind kind) => CpuParticleSchema.IsRenderer(kind) || CpuParticleSchema.IsRibbonRenderer(kind);

        // The links of a renderer card, and one by name for each parameter without a link, as on a GPU particle (#225). A value the
        // particle itself writes for its materials (Set Particle Material ...) goes before an attribute of the same name.
        private GraphNodeSnapshot Links(GraphNodeSnapshot card, GraphNodeSnapshot node, Particle particle)
        {
            var saved = ParticleMaterialBindings.ReadAll(card.Parameters);
            var links = saved.Select(link => ParticleMaterialBindings.ResolveCpuSource(card.Name, link, particle.Sources)).ToList();
            if (particle.Count > 0 && GraphNodeDefinition.Find(card.Kind)?.TypeName is "CpuParticleSpriteDraw" or "CpuParticleModelDraw" && Material(card, node) is { } material)
                foreach (var parameter in ParticleMaterialBindings.Parameters(material).DistinctBy(parameter => parameter.Id))
                    if (saved.All(link => link.ParameterId != parameter.Id) && particle.Sources.FirstOrDefault(source => source.Label == parameter.Name && source.Width == parameter.Width) is { } source &&
                        !ParticleMaterialCompilation.HasWriter(node, parameter.Name))
                        links.Add(new(parameter.Id, "Custom", source.Slot, "XYZW"[..parameter.Width]));
            return links.Count == 0 ? card : card with { Parameters = [.. (card.Parameters ?? []).Where(parameter => parameter.Id != ParticleMaterialBindings.ParameterId),
                new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.WriteAll(links))] };
        }

        private GraphNodeSnapshot? Material(GraphNodeSnapshot card, GraphNodeSnapshot node)
        {
            if (_around is null) { _around = []; Index(root); }
            if (RendererInputs.OuterPin(node.ChildGraph, card.Id, RendererInputs.MaterialPort) is not { } pin || !_around.TryGetValue(node.Id, out var graph)) return null;
            var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == pin);
            return edge is null ? null : graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId && ProceduralResourceSchema.Name(item.Kind) == "ProceduralMaterial");
        }

        // Every particle with its scope's graph, the groups in it opened and the reroutes gone.
        private void Index(GraphSnapshot scope)
        {
            var flat = GroupBoundaryLowering.Lower(RerouteLowering.Lower(scope));
            foreach (var node in flat.Nodes)
                if (CpuParticleSchema.IsContainer(node.Kind)) _around![node.Id] = flat;
                else if (node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child) Index(child);
        }

        private static (string Type, int Slot) Place(Particle? particle, string name, string type, string card, Func<string, InvalidDataException> error)
        {
            if (particle is null) throw error($"'{card}' names the custom attribute '{name}', but there is no CPU particle around it.");
            if (!particle.Places.TryGetValue(name, out var place))
                throw error($"'{card}' names the custom attribute '{name}', which '{particle.Name}' does not have" +
                    (particle.Places.Count == 0 ? "." : $" (it has: {string.Join(", ", particle.Places.Keys)}).") + " Add it to the particle's Custom Attributes, or choose another.");
            if (place.Type != type) throw error($"The custom attribute '{name}' is {VariableSchema.TypeName(place.Type)}, but '{card}' was made for {VariableSchema.TypeName(type)}. Choose the attribute again.");
            return place;
        }

        // The named pins become the numbered ones, with the value put together or taken apart beside the card.
        private static GraphNodeSnapshot StageCard(GraphNodeSnapshot node, Particle? particle, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges,
            Func<string, InvalidDataException> error)
        {
            if (particle is null) return node; // a stage that is compiled on its own has numbers already
            if (edges.Any(edge => edge.SourceNodeId == node.Id && ParticleAttributeSchema.NumberIn(edge.SourcePortId) is not null ||
                    edge.TargetNodeId == node.Id && ParticleAttributeSchema.NumberIn(edge.TargetPortId) is not null))
                throw error($"A wire of '{node.Name}' goes to a custom attribute by its number. " + RenderParticleCustomSchema.OldNumber);
            var types = ParticleAttributeSchema.Read(node.Parameters).ToDictionary(attribute => attribute.Name, attribute => attribute.Type, StringComparer.Ordinal);
            var b = new CameraLoweringBuilder("ParticleAttribute", node, nodes, edges);
            foreach (var name in edges.Where(edge => edge.SourceNodeId == node.Id).Select(edge => ParticleAttributeSchema.NameIn(edge.SourcePortId)).OfType<string>().Distinct().ToArray())
            {
                var (type, slot) = Place(particle, name, types.GetValueOrDefault(name, "Float"), node.Name, error);
                var value = ParticleChannels.Join(b, name + ":", type, [.. Enumerable.Range(slot, VariableSchema.Width(type)).Select(lane => new Source(node.Id, ParticleAttributeSchema.NumberedPrefix + lane))]);
                for (var index = 0; index < edges.Count; ++index)
                    if (edges[index].SourceNodeId == node.Id && edges[index].SourcePortId == ParticleAttributeSchema.PinId(name))
                        edges[index] = edges[index] with { SourceNodeId = value.Node, SourcePortId = value.Port };
            }
            foreach (var edge in edges.Where(edge => edge.TargetNodeId == node.Id && ParticleAttributeSchema.NameIn(edge.TargetPortId) is not null).ToArray())
            {
                var name = ParticleAttributeSchema.NameIn(edge.TargetPortId)!;
                var (type, slot) = Place(particle, name, types.GetValueOrDefault(name, "Float"), node.Name, error);
                edges.Remove(edge);
                var lanes = ParticleChannels.Split(b, name + ":", type, new(edge.SourceNodeId, edge.SourcePortId));
                for (var lane = 0; lane < lanes.Length; ++lane) b.Wire(lanes[lane], node.Id, ParticleAttributeSchema.NumberedPrefix + (slot + lane));
            }
            return particle is not { Count: > 0 } ? node : node with { Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id is not (ParticleAttributeSchema.List or ParticleAttributeSchema.NumberedCount)),
                new(ParticleAttributeSchema.NumberedCount, "int", JsonSerializer.SerializeToElement(particle.Count))] };
        }

        private static void Use(GraphNodeSnapshot node, Particle? particle, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, Func<string, InvalidDataException> error)
        {
            var set = ParticleAttributeSchema.IsSet(node.Kind);
            var b = new CameraLoweringBuilder("ParticleAttribute", node, nodes, edges);
            var type = ParticleAttributeSchema.TypeOf(node.Parameters);
            // A card that was just added has no attribute and no wire yet.
            var used = set ? edges.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "signal") : edges.Any(edge => edge.SourceNodeId == node.Id);
            int? slot = used ? Place(particle, Named(node, error), type, node.Name, error).Slot : null;
            if (set) ParticleChannels.Write(b, node, type, slot, edges);
            else if (slot is { } first)
                CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source> { [ParticleAttributeSchema.Value] = ParticleChannels.Join(b, "", type,
                    [.. Enumerable.Range(0, VariableSchema.Width(type)).Select(lane => new Source(b.Node("CpuParticleCustomRead", $"read{lane}", ("slot", "int", first + lane)), "value"))]) }, edges);
        }

        private static void RenderRead(GraphNodeSnapshot node, Particle? particle, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, Func<string, InvalidDataException> error)
        {
            if (edges.All(edge => edge.SourceNodeId != node.Id)) return;
            var name = Named(node, error);
            // The pin's type is what the wires were made for; Bool gives 1 or 0 there.
            var type = ParticleAttributeSchema.TypeOf(node.Parameters);
            var (_, slot) = Place(particle, name, type, node.Name, error);
            var b = new CameraLoweringBuilder("ParticleAttribute", node, nodes, edges);
            CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source> { [ParticleAttributeSchema.Value] = ParticleChannels.Join(b, "", RenderParticleCustomSchema.PortType(type),
                [.. Enumerable.Range(0, VariableSchema.Width(type)).Select(lane => new Source(b.Named(RenderGraphSchema.ParticleCustomKind, $"read{lane}", node.Name,
                    (RenderParticleCustomSchema.Slot, "int", slot + lane)), "value"))]) }, edges);
        }

        private static string Named(GraphNodeSnapshot node, Func<string, InvalidDataException> error) => ParticleAttributeSchema.NameOf(node.Parameters) is { Length: > 0 } name ? name
            : throw error($"'{node.Name}' names no custom attribute: choose one of its CPU particle's. " + RenderParticleCustomSchema.OldNumber);
    }
}
