using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #161 engine fixture: emit only from the tip of a cone that stands on the host's up axis (Unreal's
// /Engine/BasicShapes/Cone is Z up, in cm; Unity and Godot bind a Y-up cone of the same size). The CpuMeshSurface
// sample picks mesh points (not the surface), keeps those with effect-space height Position.y >= 0.45 m (Point Set
// Weight, a step at 0.45) and does not move them. Every engine checks that every particle sits on the tip, on the
// effect's up axis: a wrong axis or unit conversion puts the selection on the base rim or nowhere.
// Libera.Runtime.PointSetEngineMeshTip (UE), point_set_engine_mesh_tip_smoke.gd (Godot) and
// LiberaPointSetEngineMeshTipVerification (Unity) read it.
internal static class PointSetEngineMeshTip
{
    public const string ConeIdentity = "/Engine/BasicShapes/Cone.Cone";
    public const double TipHeight = .45;

    public static GraphSnapshot Graph()
    {
        var graph = PointSetGpuTests.EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create(), ConeIdentity);
        graph = PointSetCompilationTests.Weighted(graph, "Position", "y", TipHeight, TipHeight);
        return Still(graph, "vertex");
    }

    public static void Write(string directory)
    {
        var graph = Graph();
        File.WriteAllBytes(Path.Combine(directory, "engine-mesh-tip.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "engine-mesh-tip.system.txt"),
            graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }

    /// <summary>painted-mesh.lfxp: particles at the points of a mesh of the engine whose vertex colour has a red of .35 or more.</summary>
    public static void WritePainted(string directory)
    {
        var graph = PointSetGpuTests.EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create(), "/Game/FX/Painted");
        graph = Still(PointSetCompilationTests.Weighted(graph, "Color", "x", .35, .35), "vertex");
        File.WriteAllBytes(Path.Combine(directory, "painted-mesh.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "painted-mesh.system.txt"), graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }

    /// <summary>missing-mesh.lfxp: 60 particles a second on a mesh that no engine has until the game binds one (#581).</summary>
    public static void WriteMissing(string directory)
    {
        var graph = Still(PointSetCompilationTests.WithRate(PointSetGpuTests.EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create(), "/Game/FX/Rock"), 60));
        File.WriteAllBytes(Path.Combine(directory, "missing-mesh.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "missing-mesh.system.txt"), graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }

    // Launch the particles at 0 m/s without gravity, so each engine reads them where they were born. The tip picks mesh points
    // rather than places on the surface: a weighted triangle that touches the tip would spread them down the cone's side.
    internal static GraphSnapshot Still(GraphSnapshot graph, string? domain = null) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            var next = node;
            if (domain is not null && node.Kind.Value == "PointSetSample") next = With(next, "domain", "string", domain);
            if (node.Kind.Value == "MultiplyVector3" && node.Name == "Outward speed") next = With(next, "b", "vector3", new double[] { 0, 0, 0 });
            if (node.Kind.Value == "CpuParticleIntegrateMotion") next = With(next, "acceleration", "vector3", new double[] { 0, 0, 0 });
            return next.ChildGraph is { } child ? next with { ChildGraph = Still(child, domain) } : next;
        }).ToArray()
    };

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, string type, object value)
    {
        var parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != id).ToList();
        parameters.Add(new NodeParameterSnapshot(id, type, JsonSerializer.SerializeToElement(value)));
        return node with { Parameters = parameters };
    }
}
