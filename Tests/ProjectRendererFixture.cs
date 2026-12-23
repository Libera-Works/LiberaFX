using System.Text;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// project-renderer.lfxp (#302, docs/design/project-renderers.md), written by --visual-check-fixtures: draws of a project's own
/// renderer, for an engine where nothing registered it. No card makes them yet, so two Decal renderers of the compiled package
/// are rewritten to the kind "project"; project-renderer.decal.lfxp is the same package before that, for the comparison.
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
        var owner = FinishFixtures.Node("OwnerMatrix");
        var rings = Decal("Rings", 0, 5, 1);
        var floor = Decal("Floor", -3, 1, 0);
        var (group, inner) = Cell();
        var start = FinishFixtures.Node("OnStart");
        var place = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 0.0, 0, 4 }));
        var graph = new GraphSnapshot([owner, rings, floor, group, start, place],
        [
            new(owner.Id, rings.Id, "emitterMatrix", "value"), new(owner.Id, floor.Id, "emitterMatrix", "value"),
            new(owner.Id, place.Id, "parent", "value"),
            new(start.Id, group.Id, "spawn", "then"), new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value")
        ]) { AutoDestroyWhenIdle = false, FixedSeed = 1 };
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        File.WriteAllBytes(Path.Combine(directory, "project-renderer.decal.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        package = package with
        {
            RootRenderConfiguration = Rewrite(package.RootRenderConfiguration, rings.Id, sorted: true),
            Templates = [.. package.Templates.Select(item => item with { RenderConfiguration = Rewrite(item.RenderConfiguration, inner, sorted: false) })]
        };
        File.WriteAllBytes(Path.Combine(directory, "project-renderer.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, "project-renderer.nodes.txt"),
            [$"Rings {rings.Id:D}", $"Floor {floor.Id:D}", $"Cell {group.Id:D}", $"Inner {inner:D}"]);
    }

    private static GraphNodeSnapshot Decal(string name, double z, int count, double gap) =>
        ScopeDrawsFixture.Cpu(name, "CpuParticleDecalRenderer", z, count, gap);

    private static (GraphNodeSnapshot Group, Guid Inner) Cell()
    {
        var instance = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        var inner = Decal("Inner", 0, 3, 1);
        var matrix = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 1.0, 0, 0 }),
            FinishFixtures.Parameter("scale", "vector3", new[] { 2.0, 2, 2 }));
        return (FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "Cell",
            ChildGraph = new([instance, inner, matrix],
                [new(instance.Id, inner.Id, "emitterMatrix", "value"), new(matrix.Id, inner.Id, "drawMatrix", "value")])
        }, inner.Id);
    }

    private static byte[] Rewrite(byte[] configuration, Guid node, bool sorted)
    {
        var root = JsonNode.Parse(configuration)!;
        var draw = root["cpuParticles"]!.AsArray().Single(item => item!["nodeId"]!.GetValue<Guid>() == node)!.AsObject();
        if (draw["kind"]!.GetValue<string>() != "decal") throw new InvalidOperationException($"{node} is no decal.");
        draw["kind"] = "project";
        draw.Remove("maxAngle");
        draw["renderer"] = Renderer;
        draw["typeId"] = TypeId;
        draw["values"] = new JsonArray(
            new JsonObject { ["id"] = "rings", ["type"] = "int", ["value"] = new JsonArray(3) },
            new JsonObject { ["id"] = "tint", ["type"] = "float", ["value"] = new JsonArray(1, 0.5, 0.25, 1) },
            new JsonObject { ["id"] = "filled", ["type"] = "bool", ["value"] = new JsonArray(1) },
            new JsonObject { ["id"] = "label", ["type"] = "string", ["text"] = "A" });
        if (sorted)
        {
            draw["sortMode"] = "distance";
            draw["viewDependent"] = 4; // Sort
        }
        return Encoding.UTF8.GetBytes(root.ToJsonString());
    }
}
