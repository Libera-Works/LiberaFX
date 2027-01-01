using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

public static class RibbonRendererCompilerTests
{
    private static GraphNodeSnapshot Node(string id, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeId == Guid.Parse(id));
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
            definition.PortType, definition.PortCategory, Parameters: parameters);
    }

    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) =>
        new(id, type, JsonSerializer.SerializeToElement(value));

    // The draw of a card in its scope, with the plain material that Lift gives to a card without one.
    private static object Draw(GraphNodeSnapshot card, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> wires)
    {
        if (wires[card.Id].Any(edge => edge.TargetPortId == RendererInputs.MaterialPort)) return RibbonRendererCompiler.CreateDraw(card, nodes, wires);
        var plain = RibbonRendererSchema.Plain(card);
        return RibbonRendererCompiler.CreateDraw(card, nodes.Values.Append(plain).ToDictionary(node => node.Id),
            wires.SelectMany(group => group).Append(new(plain.Id, card.Id, RendererInputs.MaterialPort, "value")).ToLookup(edge => edge.TargetNodeId));
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    private static void Reject(Action action)
    {
        try
        {
            action();
        }
        catch (InvalidDataException)
        {
            return;
        }
        throw new InvalidOperationException("Expected invalid Ribbon data to be rejected.");
    }

    public static void Run()
    {
        var parsed = RibbonRendererCompiler.ParsePoints(
            "[{\"position\":[0,0,0],\"width\":2,\"color\":[1,0,0,1]}," +
            "{\"position\":[2,0,0],\"width\":3,\"color\":[0,0,1,1]}]");
        Require(parsed.Length == 2 && parsed[1].Width == 3, "Point profiles must survive parsing.");
        Reject(() => RibbonRendererCompiler.ParsePoints(
            "[{\"position\":[0,0],\"width\":1,\"color\":[1,1,1,1]}]"));
        Reject(() => RibbonRendererCompiler.ParsePoints(
            "[{\"position\":[0,0,0],\"width\":-1,\"color\":[1,1,1,1]}," +
            "{\"position\":[1,0,0],\"width\":1,\"color\":[1,1,1,1]}]"));

        // #181, #647: a Ribbon card holds no texture or material of its own; unconnected, the compiler gives it the plain material.
        var draw = Node(RibbonRendererCompiler.CpuTypeId);
        var list = Node(RibbonRendererCompiler.ListId);
        var positionDefinition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.FloatX3);
        var position = new GraphNodeSnapshot(Guid.NewGuid(), positionDefinition.Kind, "Position", 0, 0,
            positionDefinition.PortType, positionDefinition.PortCategory);
        var nodes = new[] { draw, list, position }.ToDictionary(node => node.Id);
        var edges = new[] { new GraphConnectionSnapshot(list.Id, draw.Id, "points"),
            new GraphConnectionSnapshot(position.Id, list.Id, "position0") };
        var bindings = edges.ToLookup(edge => edge.TargetNodeId);
        var options = new JsonSerializerOptions(JsonSerializerDefaults.Web);
        var result = JsonSerializer.SerializeToElement(
            Draw(draw, nodes, bindings), options);
        Require(result.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon" &&
            result.GetProperty("ribbon").GetProperty("sourceKind").GetString() == "list",
            "Draw metadata must preserve the list source.");
        Reject(() => RibbonRendererCompiler.CreateDraw(draw, nodes, bindings));
        Require(result.GetProperty("assetPath").GetString() == "builtin:procedural-material" &&
            result.GetProperty("materials").GetArrayLength() == 0 &&
            result.GetProperty("textures").GetArrayLength() == 0,
            "An unconnected Material pin draws the plain material; no material of the engine is selected in metadata.");
        // An Engine Material on the Material pin: its one slot, its texture and its parameter inputs.
        var engineDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "EngineMaterial");
        var engineSchema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "/Game/M_Trail", "M_Trail",
            [new("Trail", "texture", JsonSerializer.SerializeToElement("/Game/T_Trail"), 2, -1),
             new("Glow", "scalar", JsonSerializer.SerializeToElement(2.0), 2, -1)])]);
        var engineMaterial = new GraphNodeSnapshot(Guid.NewGuid(), engineDefinition.Kind, "Trail material", 0, 0,
            engineDefinition.PortType, engineDefinition.PortCategory, Parameters: [Parameter("materialSchema", "string", engineSchema)]);
        var engineNodes = new[] { draw, list, position, engineMaterial }.ToDictionary(node => node.Id);
        var engineEdges = edges.Append(new GraphConnectionSnapshot(engineMaterial.Id, draw.Id, RendererInputs.MaterialPort, "value")).ToArray();
        var engineDraw = JsonSerializer.SerializeToElement(Draw(draw, engineNodes,
            engineEdges.ToLookup(edge => edge.TargetNodeId)), options);
        Require(engineDraw.GetProperty("assetPath").GetString() == "builtin:engine-material" &&
            engineDraw.GetProperty("materials")[0].GetProperty("path").GetString() == "/Game/M_Trail" &&
            engineDraw.GetProperty("textures")[0].GetProperty("path").GetString() == "/Game/T_Trail" &&
            engineDraw.GetProperty("inputs").EnumerateArray().Any(item => item.TryGetProperty("materialParameter", out var parameter) &&
                parameter.ValueKind == JsonValueKind.Object && parameter.GetProperty("name").GetString() == "Glow"),
            "An Engine Material on the Ribbon's Material pin brings its slot, texture and parameters: " + engineDraw);
        // #186 Loop: off by default; on, the ribbon definition says so and Core closes every strip.
        Require(!result.GetProperty("ribbon").GetProperty("loop").GetBoolean(), "Loop must be off by default.");
        var looped = draw with { Parameters = [Parameter("loop", "bool", true)] };
        var loopedNodes = new[] { looped, list, position }.ToDictionary(node => node.Id);
        var loopedDraw = JsonSerializer.SerializeToElement(Draw(looped, loopedNodes,
            edges.Select(edge => edge.TargetNodeId == draw.Id ? edge with { TargetNodeId = looped.Id } : edge)
                .ToLookup(edge => edge.TargetNodeId)), options);
        Require(loopedDraw.GetProperty("ribbon").GetProperty("loop").GetBoolean(), "Loop must reach the ribbon definition.");
        var input = result.GetProperty("inputs").EnumerateArray().Single(item =>
            item.GetProperty("id").GetString() == "position0");
        Require(input.GetProperty("sourceNodeId").GetGuid() == position.Id &&
            input.GetProperty("width").GetInt32() == 3, "Connected position must stay a VM binding.");
        var exported = SpawnableGroupPackageBinary.Deserialize(
            EffectBinary.Compile(RibbonTestGraphs.Direct(new GraphSnapshot(nodes.Values.ToArray(), edges))));
        var index = new AssetReferenceIndex([new ReferenceSource(
            new ReferenceResource("project:ribbon", ReferenceResourceKind.Project, "Ribbon", "project"),
            new GraphSnapshot(nodes.Values.ToArray(), edges))]);
        Require(index.Errors.Count == 0 && index.Uses.All(use => use.NodeId != draw.Id),
            "A Ribbon card references no asset itself: its material does.");
        Require(BinaryPrimitives.ReadUInt32LittleEndian(exported.ParentBytecode.AsSpan(8, 4)) == 1,
            "Point metadata must not become VM instructions or discard its numeric source.");
        using (var scene = JsonDocument.Parse(exported.RootRenderConfiguration))
        {
            Require(scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single()
                    .GetProperty("kind").GetString() == "ribbon" &&
                    scene.RootElement.GetProperty("proceduralResources").GetArrayLength() == 1,
                "Unified export must preserve the Ribbon draw, with the plain material.");
        }

        // Cards without a material share the plain one; another exposure is another material.
        var second = Node(RibbonRendererCompiler.CpuTypeId);
        var third = Node(RibbonRendererCompiler.CpuTypeId, Parameter("exposureCompensation", "float", 1.0));
        var three = SpawnableGroupPackageBinary.Deserialize(EffectBinary.Compile(RibbonTestGraphs.Direct(new GraphSnapshot(
            [draw, second, third, list], [.. new[] { draw, second, third }.Select(card => new GraphConnectionSnapshot(list.Id, card.Id, "points"))]))));
        using (var scene = JsonDocument.Parse(three.RootRenderConfiguration))
        {
            var materials = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().ToDictionary(item => item.GetProperty("nodeId").GetGuid(), item => item.GetProperty("proceduralMaterial").GetGuid());
            Require(materials[draw.Id] == materials[second.Id] && materials[third.Id] != materials[draw.Id] && scene.RootElement.GetProperty("proceduralResources").GetArrayLength() == 2,
                "Two of three ribbons without a material share one: " + scene.RootElement);
        }

        var history = Node(RibbonRendererCompiler.HistoryId);
        nodes = new[] { draw, history, position }.ToDictionary(node => node.Id);
        edges = [new(history.Id, draw.Id, "points"), new(position.Id, history.Id, "position")];
        result = JsonSerializer.SerializeToElement(Draw(draw,
            nodes, edges.ToLookup(edge => edge.TargetNodeId)), options);
        Require(result.GetProperty("ribbon").GetProperty("capacity").GetInt32() == 64 &&
            result.GetProperty("ribbon").GetProperty("maxAge").GetDouble() == 1,
            "History defaults must reach metadata.");
        Reject(() => Draw(draw, nodes,
            Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)));
        // #149: Max Length, Point spacing and Tile (World) reach the history plane; out-of-range values are rejected.
        var limited = history with { Parameters = [Parameter("maxLength", "float", 2.5), Parameter("minDistance", "float", .05)] };
        var worldDraw = draw with { Parameters = [.. draw.Parameters!, Parameter("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 4),
            Parameter("repeatLength", "float", .5)] };
        var limitedNodes = new[] { worldDraw, limited, position }.ToDictionary(node => node.Id);
        var limitedEdges = new GraphConnectionSnapshot[] { new(limited.Id, worldDraw.Id, "points"), new(position.Id, limited.Id, "position") };
        result = JsonSerializer.SerializeToElement(Draw(worldDraw,
            limitedNodes, limitedEdges.ToLookup(edge => edge.TargetNodeId)), options);
        var plane = result.GetProperty("ribbon");
        Require(plane.GetProperty("maxLength").GetDouble() == 2.5 && plane.GetProperty("minDistance").GetDouble() == .05 &&
            plane.GetProperty("uvMode").GetString() == "tileWorld" && plane.GetProperty("repeatLength").GetDouble() == .5,
            "History Max Length, Point spacing and Tile (World) must reach the ribbon plane.");
        Reject(() => Draw(worldDraw,
            new[] { worldDraw, limited with { Parameters = [Parameter("maxLength", "float", -1d)] }, position }.ToDictionary(node => node.Id),
            limitedEdges.ToLookup(edge => edge.TargetNodeId)));

        var procTexDef = GraphNodeDefinition.All.Single(d => d.TypeName == "ProceduralTexture");
        var procMatDef = GraphNodeDefinition.All.Single(d => d.TypeName == "ProceduralMaterial");
        var floatDef = GraphNodeDefinition.All.Single(d => d.Kind == GraphNodeKind.Float);
        var procTex = new GraphNodeSnapshot(Guid.NewGuid(), procTexDef.Kind, "ProcTex", 0, 0,
            procTexDef.PortType, procTexDef.PortCategory);
        var procMat = new GraphNodeSnapshot(Guid.NewGuid(), procMatDef.Kind, "ProcMat", 0, 0,
            procMatDef.PortType, procMatDef.PortCategory);

        var procDrawMat = Node(RibbonRendererCompiler.CpuTypeId);
        var procMatExport = SpawnableGroupPackageBinary.Deserialize(
            EffectBinary.Compile(RibbonTestGraphs.Direct(new GraphSnapshot(
                [procDrawMat, list, procMat, procTex],
                [new(list.Id, procDrawMat.Id, "points"),
                 new(procMat.Id, procDrawMat.Id, RendererInputs.MaterialPort, "value"),
                 new(procTex.Id, procMat.Id, "texture0", "value")]))));
        using (var scene = JsonDocument.Parse(procMatExport.RootRenderConfiguration))
        {
            var root = scene.RootElement;
            var planeNode = root.GetProperty("cpuParticles").EnumerateArray().Single();
            var resourceIds = root.GetProperty("proceduralResources").EnumerateArray()
                .Select(r => r.GetProperty("nodeId").GetGuid()).ToHashSet();
            Require(planeNode.GetProperty("assetPath").GetString() == "builtin:procedural-material" &&
                planeNode.GetProperty("proceduralMaterial").GetGuid() == procMat.Id &&
                resourceIds.Contains(procMat.Id) && resourceIds.Contains(procTex.Id),
                "RibbonDraw must compile with ProceduralMaterial and collect both material and its sampled textures.");
        }

        var hostSchema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "/Game/M_Ribbon", "M_Ribbon",
        [
            new EngineMaterialParameter("Opacity", "scalar", JsonSerializer.SerializeToElement(0.5), 2, -1),
            new EngineMaterialParameter("MaskTex", "texture", JsonSerializer.SerializeToElement("/Game/T_Mask"), 2, -1)
        ])]);
        // #181: the host material is an Engine Material on the card's Material pin; its parameter pins take graph values.
        var hostMaterialDefinition = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var hostDrawDef = RenderNodeSchema.Effective(hostMaterialDefinition, [Parameter("materialSchema", "string", hostSchema)]);
        var opacityParamId = RenderNodeSchema.Read(hostDrawDef, [Parameter("materialSchema", "string", hostSchema)])
            .Single(p => p.Name == "Opacity").Id;
        var opacitySource = new GraphNodeSnapshot(Guid.NewGuid(), floatDef.Kind, "OpacitySrc", 0, 0,
            floatDef.PortType, floatDef.PortCategory);
        var hostDraw = Node(RibbonRendererCompiler.CpuTypeId);
        var hostMaterial = new GraphNodeSnapshot(Guid.NewGuid(), hostMaterialDefinition.Kind, "M_Ribbon", 0, 0,
            hostMaterialDefinition.PortType, hostMaterialDefinition.PortCategory, Parameters: [Parameter("materialSchema", "string", hostSchema)]);
        var hostExport = SpawnableGroupPackageBinary.Deserialize(
            EffectBinary.Compile(RibbonTestGraphs.Direct(new GraphSnapshot(
                [hostDraw, list, opacitySource, hostMaterial],
                [new(list.Id, hostDraw.Id, "points"),
                 new(hostMaterial.Id, hostDraw.Id, RendererInputs.MaterialPort, "value"),
                 new(opacitySource.Id, hostMaterial.Id, opacityParamId)]))));
        using (var scene = JsonDocument.Parse(hostExport.RootRenderConfiguration))
        {
            var planeNode = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single();
            var matSlot = planeNode.GetProperty("materials").EnumerateArray().Single();
            var texEntry = planeNode.GetProperty("textures").EnumerateArray().Single();
            var matInput = planeNode.GetProperty("inputs").EnumerateArray()
                .Single(item => item.GetProperty("id").GetString() == opacityParamId);
            Require(matSlot.GetProperty("slot").GetInt32() == 0 &&
                matSlot.GetProperty("path").GetString() == "/Game/M_Ribbon" &&
                texEntry.GetProperty("name").GetString() == "MaskTex" &&
                texEntry.GetProperty("path").GetString() == "/Game/T_Mask" &&
                matInput.GetProperty("sourceNodeId").GetGuid() == opacitySource.Id &&
                matInput.GetProperty("materialParameter").GetProperty("name").GetString() == "Opacity",
                "RibbonDraw must export host material slots, textures, and animated material parameters.");
        }
    }
}
