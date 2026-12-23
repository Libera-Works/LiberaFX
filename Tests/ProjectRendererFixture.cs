using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// project-renderer.lfxp (#302, docs/design/project-renderers.md), written by --visual-check-fixtures: draws of a project's own
/// renderer (ProjectRendererTests.Load), for an engine where nothing registered it. project-renderer.decal.lfxp is the same effect
/// with Decal renderers in their place, for the comparison.
///   Rings: five particles 1 m apart along x at z = 0, drawn from far to near (sort mode Distance).
///   Floor: one decal at z = -3; it stays a decal and must be drawn.
///   Cell: a Spawnable Group at (0, 0, 4), spawned once at the start; its three particles have a Draw Matrix (scale 2, x + 1).
/// Both project draws name the same renderer. project-renderer.nodes.txt has the node ids.
/// </summary>
internal static class ProjectRendererFixture
{
    public const string Renderer = "tests.renderers.fx/Rings", TypeId = "30200000-0000-4000-8000-000000000001";

    public static void Write(string directory)
    {
        var folder = Path.Combine(directory, "project-renderer.nodes");
        Directory.CreateDirectory(folder);
        var card = ProjectRendererTests.Load(folder);
        var (decals, nodes) = Graph();
        File.WriteAllBytes(Path.Combine(directory, "project-renderer.decal.lfxp"), Package(decals));
        // The same nodes with the same ids: Core's test compares the draws of both packages.
        GraphNodeSnapshot Own(GraphNodeSnapshot node) => node.Name switch
        {
            "Rings" => node with { ChildGraph = Replace(node.ChildGraph!, card, "Distance") },
            "Inner" => node with { ChildGraph = Replace(node.ChildGraph!, card, ParticleSort.None) },
            "Cell" => node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(Own)] } },
            _ => node
        };
        var graph = decals with { Nodes = [.. decals.Nodes.Select(Own)] };
        ProjectNodePacks.Use([], "tests");
        try { File.WriteAllBytes(Path.Combine(directory, "project-renderer.lfxp"), Package(graph)); }
        finally { ProjectNodePacks.Use([], null); }
        File.WriteAllLines(Path.Combine(directory, "project-renderer.nodes.txt"), nodes);
        Directory.Delete(folder, recursive: true);
    }

    private static byte[] Package(GraphSnapshot graph)
    {
        GraphValidator.ValidateDocument(graph);
        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    }

    // Every draw is a decal.
    private static (GraphSnapshot Graph, string[] Nodes) Graph()
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var rings = Draw("Rings", 0, 5, 1, null);
        var floor = Draw("Floor", -3, 1, 0, null);
        var (group, inner) = Cell();
        var start = FinishFixtures.Node("OnStart");
        var place = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 0.0, 0, 4 }));
        return (new GraphSnapshot([owner, rings, floor, group, start, place],
        [
            new(owner.Id, rings.Id, "emitterMatrix", "value"), new(owner.Id, floor.Id, "emitterMatrix", "value"),
            new(owner.Id, place.Id, "parent", "value"),
            new(start.Id, group.Id, "spawn", "then"), new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value")
        ]) { AutoDestroyWhenIdle = false, FixedSeed = 1 },
        [$"Rings {rings.Id:D}", $"Floor {floor.Id:D}", $"Cell {group.Id:D}", $"Inner {inner:D}"]);
    }

    /// <summary>A CPU system whose decal card is replaced by <paramref name="card"/>; the material pin stays.</summary>
    internal static GraphNodeSnapshot Draw(string name, double z, int count, double gap, GraphNodeDefinition? card, string sort = ParticleSort.None)
    {
        var system = ScopeDrawsFixture.Cpu(name, "CpuParticleDecalRenderer", z, count, gap);
        return card is null ? system : system with { ChildGraph = Replace(system.ChildGraph!, card, sort) };
    }

    internal static GraphSnapshot Replace(GraphSnapshot child, GraphNodeDefinition card, string sort) => child with
    {
        Nodes = [.. child.Nodes.Select(node => !DrawOrder.IsRenderer(node.Kind) ? node : RenderGraphSchema.WithDefault(node with
        {
            Kind = card.Kind, Name = card.Name, Parameters = [FinishFixtures.Parameter(ParticleSort.ParameterId, "string", sort)], ChildGraph = null
        }))]
    };

    private static (GraphNodeSnapshot Group, Guid Inner) Cell()
    {
        var instance = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        var inner = Draw("Inner", 0, 3, 1, null);
        var matrix = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 1.0, 0, 0 }),
            FinishFixtures.Parameter("scale", "vector3", new[] { 2.0, 2, 2 }));
        return (FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "Cell",
            ChildGraph = new([instance, inner, matrix],
                [new(instance.Id, inner.Id, "emitterMatrix", "value"), new(matrix.Id, inner.Id, "drawMatrix", "value")])
        }, inner.Id);
    }
}
