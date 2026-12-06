using System.Text.Json;
using System.Text.Json.Serialization;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

/// <summary>Editable Y-up, metre-based source graphs with no imported assets.</summary>
public static class ParticleSamples
{
    public static IReadOnlyList<string> Names { get; } =
        ["CpuRadial", "CpuFountain", "CpuMeshSurface", "GpuCurl100k", "GpuCurlTurbulence", "GpuFluidVelocity", "CpuRibbonGlow", "FluidSmoke", "FluidInk", "FluidWater", "FluidShallowWater", "FluidFire", "Fireworks"];

    public static GraphSnapshot Create(string name)
    {
        if (!Names.Contains(name, StringComparer.Ordinal)) throw new ArgumentException("Unknown particle/fluid sample.", nameof(name));
        if (name == "Fireworks") return Fireworks();
        if (name == "GpuFluidVelocity") return FluidVelocity();
        if (name == "CpuRibbonGlow") return RibbonGlow();
        var root = new Builder();
        if (name is "CpuRadial" or "CpuFountain" or "CpuMeshSurface")
        {
            var system = root.System(name == "CpuFountain", name == "CpuFountain" ? 0 : 256,
                name == "CpuFountain" ? 300 : 0, 3, [0.2, 0.65, 1, 1], mesh: name == "CpuMeshSurface");
            if (name == "CpuMeshSurface")
            {
                var mesh = root.Add("ProceduralModel", "Emitter sphere", ("proceduralState", "proceduralState",
                    ProceduralResourceSchema.Encode(new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 })));
                root.Wire(mesh, system.Node, CpuParticleSchema.PortId(system.MeshInput!.Value), "value");
            }
        }
        else
        {
            var state = new GpuEditorState
            {
                ResourceAssetPaths = new() { ["billboardTexture"] = "builtin:white" },
                RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
            };
            if (name == "GpuCurl100k")
            {
                state = state with { Program = GpuSamples.CreateCurlCloud() };
            }
            else if (name == "GpuCurlTurbulence")
            {
                state = state with { Program = GpuSamples.CreateCurlTurbulence() };
            }
            else
            {
                var model = name switch
                {
                    "FluidWater" => Fluid2DModel.FreeSurface,
                    "FluidShallowWater" => Fluid2DModel.ShallowWater,
                    "FluidFire" => Fluid2DModel.Combustion,
                    _ => Fluid2DModel.Smoke
                };
                var fluid = Fluid2DPresets.Create(model);
                if (name == "FluidInk") fluid = fluid with
                {
                    ColorR = .12f, ColorG = .3f, ColorB = 1, Buoyancy = 0,
                    SourceVelocityY = .8f, Vorticity = .4f, DensityDissipation = .05f
                };
                state = state with { Fluid2D = fluid,
                    FluidRenderer = new(Fluid2DPresets.RendererMaterial(model), 1) };
            }
            var gpuNode = root.Add(state.Fluid2D is null ? "GpuParticle" : GpuParticleEditorService.FluidKind.Value, name, (GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
            if (name == "GpuCurlTurbulence")
            {
                var tex = root.Add("ProceduralTexture", "Glow texture");
                var mat = root.Add("ProceduralMaterial", "Glow material");
                root.Wire(tex, mat, "texture0", "value");
                root.Wire(mat, gpuNode, "proceduralMaterial", "value");
            }
        }
        root.Comment(name == "GpuCurlTurbulence"
            ? "GpuCurlTurbulence · X right / Y up / Z forward · metres\n" +
              "Curl Noise moves the particles; Turbulence varies its strength.\n" +
              "Capacity 4,096; 240 particles per second. Preview: 60 FPS, frames 0–1200.\n" +
              "カールノイズで動かし、タービュランスで強さを変化。実 GPU の接続先で確認してください。"
            : name + " · X right / Y up / Z forward · metres\n" +
            "CPU samples use a generated radial glow texture; no image import is required.\n" +
            "GPU Curl: capacity 100,000; particles fill gradually. Fluid2D: edit typed Flow controls.\n" +
            "Suggested preview: 60 FPS, frames 0–1200.\n" +
            "Yアップ・メートル単位。CPUは生成グロー画像を使用。GPU/フルイドは実GPUの接続先で確認してください。");
        return root.Graph;
    }

    // World Field, ribbon shape (#82): sparks glow while they drift near a particle stream.
    private static GraphSnapshot RibbonGlow()
    {
        var root = new Builder();
        root.System(true, 0, 90, 1.6, [.35, .7, 1, 1], launch: true, name: "Ribbon stream", size: .06);
        root.System(false, 0, 60, 3, [1, .75, .3, 1], name: "Sparks", worldFieldRead: RibbonGlowField);
        root.Comment("CpuRibbonGlow · World Field (ribbon) → CPU particles\n" +
            "The blue stream is tagged Libra.Trail. The Field graph's Stream collects Libra.Trail particles as a ribbon (consecutive particles joined) within 0.8, including this effect. Each spark reads it and glows while it is near the stream.\n" +
            "Open the Field graph and Sparks → Update. Preview: 60 FPS, frames 0–600.\n" +
            "青い流れには Libra.Trail タグ。Field グラフの Stream がそれを粒子をつないだリボンとして集め、火花は近くにいる間だけ明るく光ります。");
        var graph = root.Graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name == "Ribbon stream"
                ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libra.Trail"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var container);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", "Stream", ("fieldName", "string", RibbonGlowField), ("radius", "float", .8d),
            ("excludeSelf", "bool", false), ("shape", "int", 1), ("maxSources", "int", 4096));
        var child = fields.Graph;
        child = child with
        {
            Nodes = child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libra.Trail"]) }).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    private const string RibbonGlowField = "Stream";

    private static GraphSnapshot FluidVelocity()
    {
        var root = new Builder();
        var fluid = new GpuEditorState
        {
            Fluid2D = Fluid2DPresets.Create(Fluid2DModel.Smoke, 64, 64),
            FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1),
            FluidAutomaticPlane = false
        };
        var producer = root.Add("Fluid2D", "Fluid 2D smoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(fluid, GpuParticleEditorService.Json)));
        var particles = new GpuEditorState
        {
            Program = GpuSamples.CreateFluidVelocityParticles(producer),
            ResourceAssetPaths = new() { ["billboardTexture"] = "builtin:white" },
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        };
        var gpuParticles = root.Add("GpuParticle", "Particles following fluid", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(particles, GpuParticleEditorService.Json)));
        var gpuTex = root.Add("ProceduralTexture", "Glow texture");
        var gpuMat = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(gpuTex, gpuMat, "texture0", "value");
        root.Wire(gpuMat, gpuParticles, "proceduralMaterial", "value");
        root.Comment("GpuFluidVelocity · Fluid 2D fields → GPU particles\n" +
            "The smoke runs first. Particles sample its velocity and density fields: velocity moves them, density makes them glow.\n" +
            "64 × 64 cells; 100 particles per second. Preview: 60 FPS, frames 0–600. Fields play on Unreal first.\n" +
            "粒子が Fluid 2D の速度と密度の Field を読み、流れに乗って煙の濃い所で明るくなります。");
        return root.Graph;
    }

    public static Task SaveAsync(Stream stream, string name)
    {
        var graph = Create(name);
        var state = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle,
            Nodes = graph.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name, node.Kind.Value,
                node.X, node.Y, node.Curve, node.ChildGraph, node.Parameters)).ToList(),
            Connections = graph.Connections.Select(edge => new LiberaFxProjectConnection(edge.SourceNodeId,
                edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)).ToList(),
            History = new(state, state, Guid.NewGuid(), 1, [new(state, null, null, name, "Main", false, graph)])
        };
        return JsonSerializer.SerializeAsync(stream, document, new JsonSerializerOptions
        { WriteIndented = true, Converters = { new JsonStringEnumConverter() } });
    }

    private static GraphSnapshot Fireworks()
    {
        var root = new Builder();
        var start = root.Add("OnStart", "Launch once");
        var launch = new Builder();
        launch.System(true, 1, 0, 1.2, [2, .8, .1, 1], launch: true);
        launch.Add("LifeTime", "Launch duration", ("seconds", "float", 1.2));
        var final = launch.Add("SpawnOutputVector3", "Burst centre",
            ("value", "vector3", new double[] { 0, 5.04, 0 }));
        var launchGroup = root.AddChild("SpawnableGroup", "Launch", launch.Graph);
        var burst = new Builder();
        var center = burst.Add("SpawnInputVector3", "Captured burst centre");
        var system = burst.System(false, 384, 0, 2.5, [1, .3, .08, 1], externalPosition: true);
        burst.Wire(center, system.Node, CpuParticleSchema.PortId(system.PositionInput!.Value));
        burst.Add("LifeTime", "Burst duration", ("seconds", "float", 2.5));
        var burstGroup = root.AddChild("SpawnableGroup", "Burst", burst.Graph);
        root.Wire(start, launchGroup, "spawn", "then");
        root.Wire(launchGroup, burstGroup, "spawn", "destroy");
        root.Wire(launchGroup, burstGroup, SpawnableGroupSchema.PortId(center), SpawnableGroupSchema.OutputPortId(final));
        root.Comment("Fireworks · Y-up / metres · generated radial glow sprites\n" +
            "Launch 1.2 s → capture centre → burst 384 CPU particles, gravity and fade.\n" +
            "Preview: 60 FPS, frames 0–300.\n打ち上げ後に384粒子を放射。外部テクスチャーは不要です。");
        return root.Graph;
    }

    private sealed class Builder
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        public GraphSnapshot Graph
        {
            get
            {
                var nonComments = _nodes.Where(n => n.Kind != GraphNodeKind.Comment).ToArray();
                var depth = nonComments.ToDictionary(n => n.Id, _ => 0);
                for (var pass = 0; pass < nonComments.Length; pass++)
                {
                    var changed = false;
                    foreach (var edge in _edges)
                    {
                        if (depth.TryGetValue(edge.SourceNodeId, out var srcDepth) &&
                            depth.TryGetValue(edge.TargetNodeId, out var dstDepth) &&
                            dstDepth <= srcDepth)
                        {
                            depth[edge.TargetNodeId] = srcDepth + 1;
                            changed = true;
                        }
                    }
                    if (!changed) break;
                }
                var rowByDepth = new Dictionary<int, int>();
                var laidOut = new List<GraphNodeSnapshot>(_nodes.Count);
                var maxDepth = depth.Count > 0 ? depth.Values.Max() : 0;
                var commentRow = 0;
                foreach (var n in _nodes)
                {
                    if (n.Kind == GraphNodeKind.Comment)
                    {
                        laidOut.Add(n with { X = (maxDepth + 1) * 320, Y = commentRow++ * 240 });
                    }
                    else
                    {
                        var col = depth[n.Id];
                        var row = rowByDepth.GetValueOrDefault(col);
                        rowByDepth[col] = row + 1;
                        laidOut.Add(n with { X = col * 320, Y = row * 210 });
                    }
                }
                return new(laidOut.ToArray(), _edges.ToArray());
            }
        }
        public Guid Add(string kind, string name, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item =>
                item.Kind.Value == kind || (item.TypeName == kind && item.Namespace == "LiberaFx"));
            var id = Guid.NewGuid(); var index = _nodes.Count;
            _nodes.Add(RenderGraphSchema.WithDefault(new(id, definition.Kind, name, index % 4 * 300, index / 4 * 210,
                definition.PortType, definition.PortCategory, Parameters: values.Select(value =>
                    new NodeParameterSnapshot(value.Id, value.Type, value.Value is JsonElement element
                        ? element.Clone() : JsonSerializer.SerializeToElement(value.Value))).ToArray())));
            return id;
        }
        public Guid AddChild(string kind, string name, GraphSnapshot child,
            params (string Id, string Type, object Value)[] values)
        {
            var id = Add(kind, name, values); _nodes[^1] = _nodes[^1] with { ChildGraph = child }; return id;
        }
        public (Guid Node, GraphSnapshot Graph) AddGroup(LiberaFx.Services.Assets.GroupAsset asset)
        {
            var idMap = asset.Graph.Nodes.ToDictionary(node => node.Id, _ => Guid.NewGuid());
            var remapped = asset.Graph with
            {
                Nodes = asset.Graph.Nodes.Select(node => node with { Id = idMap[node.Id] }).ToArray(),
                Connections = asset.Graph.Connections.Select(edge => edge with
                {
                    SourceNodeId = idMap[edge.SourceNodeId],
                    TargetNodeId = idMap[edge.TargetNodeId]
                }).ToArray()
            };
            var id = Add("GraphGroup", asset.Name);
            _nodes[^1] = _nodes[^1] with
            {
                ChildGraph = remapped,
                GroupAsset = new GroupAssetReference(asset.Id, asset.Revision, false)
            };
            return (id, remapped);
        }
        public Guid AddCurve(string name, FCurveSnapshot curve)
        {
            var id = Add("FloatFCurve", name);
            _nodes[^1] = _nodes[^1] with { Curve = curve };
            return id;
        }
        public void Wire(Guid source, Guid target, string? input, string? output = null) =>
            _edges.Add(new(source, target, input, output));
        public void Comment(string text) => Add("Comment", "Sample guide",
            ("text", "string", text), ("width", "float", 680d), ("height", "float", 220d));

        public (Guid Node, Guid? PositionInput, Guid? MeshInput) System(bool fountain, int burst, double rate, double life,
            double[] color, bool launch = false, bool externalPosition = false, bool mesh = false,
            string? name = null, string? worldFieldRead = null, double size = .14)
        {
            var spawn = new Builder();
            var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
            Guid? positionInput = externalPosition ? spawn.Add("CpuParticleInputVector3", "Emission centre") : null;
            Guid? meshInput = mesh ? spawn.Add("CpuParticleInputMesh", "Emitter Mesh") : null;
            var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
            spawn.Wire(entry, spawnOut, "signal", "then");
            if (positionInput is { } center) spawn.Wire(center, spawnOut, "position");
            var meshInfo = mesh ? spawn.Add("CpuParticleGetMeshInfo", "Get Mesh Info") : Guid.Empty;
            if (mesh)
            {
                var emitterIn = spawn.Add("CpuParticleEmitterInput", "Emitter input");
                var transformPoint = spawn.Add("TransformPoint", "Transform mesh point");
                spawn.Wire(meshInput!.Value, meshInfo, "mesh", "value");
                spawn.Wire(meshInfo, transformPoint, "point", "surfacePosition");
                spawn.Wire(emitterIn, transformPoint, "matrix", "matrix");
                spawn.Wire(transformPoint, spawnOut, "position", "value");
            }
            var shape = spawn.Add("CpuParticleEmitterSphere", "Deterministic random direction", ("radius", "float", 1d));
            Guid direction;
            if (fountain)
            {
                var horizontal = spawn.Add("MultiplyVector3", "Horizontal spread", ("b", "vector3",
                    launch ? new double[] { 0, 0, 0 } : new double[] { .7, 0, .7 }));
                spawn.Wire(shape, horizontal, "a", "value");
                direction = spawn.Add("AddVector3", "Upward velocity", ("b", "vector3",
                    new double[] { 0, launch ? 6 : 5, 0 }));
                spawn.Wire(horizontal, direction, "a");
            }
            else
            {
                var normalized = spawn.Add("NormalizeVector3", "Sphere direction");
                spawn.Wire(mesh ? meshInfo : shape, normalized, "a", mesh ? "surfaceNormal" : "value");
                direction = spawn.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new double[] { 3, 3, 3 }));
                spawn.Wire(normalized, direction, "a", "value");
            }
            spawn.Wire(direction, spawnOut, "velocity");
            var lifetime = spawn.Add("Float", "Particle lifetime", ("value", "float", life));
            spawn.Wire(lifetime, spawnOut, "life");
            var diameter = spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new double[] { size, size }));
            spawn.Wire(diameter, spawnOut, "size");
            var tint = spawn.Add("Color", "Initial tint", ("value", "color", color));
            spawn.Wire(tint, spawnOut, "color");

            var update = new Builder();
            var tick = update.Add("CpuParticleStageEvent", "Update");
            var attrsIn = update.Add("CpuParticleAttributesInput", "Particle attributes");
            var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity", ("acceleration", "vector3",
                new double[] { 0, launch ? -3 : fountain ? -9.81 : -1.5, 0 }));
            update.Wire(attrsIn, motion, "position", "position");
            update.Wire(attrsIn, motion, "velocity", "velocity");
            update.Wire(attrsIn, motion, "delta", "stepDelta");
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.TryCreate(
                LiberaFx.Services.Assets.CpuParticleModuleLibrary.NormalizeAgeId, out var normalizeAgeAsset);
            var (normAgeId, normGraph) = update.AddGroup(normalizeAgeAsset);
            var ageInPort = GroupBoundarySchema.InputPortId(
                normGraph.Nodes.Single(n => n.Kind.Value == "GroupInputFloat" && n.Name == "Age").Id);
            var lifeInPort = GroupBoundarySchema.InputPortId(
                normGraph.Nodes.Single(n => n.Kind.Value == "GroupInputFloat" && n.Name == "Life").Id);
            var normOutPort = GroupBoundarySchema.OutputPortId(
                normGraph.Nodes.Single(n => n.Kind.Value == "GroupOutputFloat").Id);
            update.Wire(attrsIn, normAgeId, ageInPort, "age");
            update.Wire(attrsIn, normAgeId, lifeInPort, "life");

            var fadeCurveId = update.AddCurve("Fade out curve", new FCurveSnapshot([
                new FCurveKey(Guid.NewGuid(), 0.0, 1.0, 0.0, 0.0, CurveInterpolation.Linear),
                new FCurveKey(Guid.NewGuid(), 1.0, 0.0, 0.0, 0.0, CurveInterpolation.Linear)
            ]));
            update.Wire(normAgeId, fadeCurveId, "time", normOutPort);
            var rgba = update.Add("ComposeVector4", "Tint and opacity", ("r", "float", color[0]),
                ("g", "float", color[1]), ("b", "float", color[2]));
            if (worldFieldRead is { } fieldName)
            {
                // World Field (#82): brighter while near the stream's particle ribbon.
                var field = update.Add("CpuParticleWorldField", "Near the stream", ("field", "string", fieldName));
                var glow = update.Add("Add", "Base glow + ribbon influence", ("b", "float", .12d));
                update.Wire(field, glow, "a", "influence");
                var opacity = update.Add("Multiply", "Fade × glow");
                update.Wire(fadeCurveId, opacity, "a");
                update.Wire(glow, opacity, "b");
                update.Wire(opacity, rgba, "a");
            }
            else update.Wire(fadeCurveId, rgba, "a");
            var asColor = update.Add("Vector4ToColor", "Particle color"); update.Wire(rgba, asColor, "a", "value");
            var attrsOut = update.Add("CpuParticleAttributesOutput", "Update output");
            update.Wire(tick, attrsOut, "signal", "then");
            update.Wire(motion, attrsOut, "position", "position");
            update.Wire(motion, attrsOut, "velocity", "velocity");
            update.Wire(asColor, attrsOut, "color");

            var particle = new Builder();
            particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
            particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
            var inputMat = particle.Add("CpuParticleInputMaterial", "Material");
            var drawId = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
                ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0),
                ("blendMode", "string", "Additive"));
            particle.Wire(inputMat, drawId, "material", "value");
            var cpuNode = AddChild("CpuParticle", name ?? (fountain ? "Fountain" : "Radial burst"), particle.Graph,
                ("capacity", "int", 4096), ("burst", "int", burst), ("rate", "float", rate));
            var procTex = Add("ProceduralTexture", "Glow texture");
            var procMat = Add("ProceduralMaterial", "Glow material");
            Wire(procTex, procMat, "texture0", "value");
            Wire(procMat, cpuNode, CpuParticleSchema.PortId(inputMat), "value");
            return (cpuNode, positionInput, meshInput);
        }
    }
}
