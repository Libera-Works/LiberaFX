using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Materials;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #300 stage 6 (docs/design/shared-materials.md): one effect per renderer that passes material parameters, shared by the
// engine checks. --material-parameter-fixtures DIR writes
//   parameters-{cpu,gpu}-{sprite,model}.lfxp   a particle a second rises at 1 m/s from the owner for 4 s; its material, the Engine
//                                              Material MaterialPath, gets studio.params/Glow = (world x / 8 + 0.5,
//                                              world y / 8, 0, 0.75) and studio.params/Rim unconnected (its default). The
//                                              models ask for libera.params/ParticleTime too; a sprite always has it.
//   plain-{cpu,gpu}-{sprite,model}.lfxp        the same effects without material parameters (the cost of not using them)
//   glow-{cpu,gpu}-model.lfxp                  models that pass studio.params/Glow alone: their first channel is 32, so every
//                                              one of LIBERA FX's own parameters must show its default
//   world-{cpu,gpu}-{sprite,model}.lfxp        the two world ports (#375, docs/design/material-axes.md): World Offset and World Direction
//                                              are both the way from the particle to WorldMarker, in effect axes and metres
//   world-{cpu,direct,gpu}-shape.lfxp          the same Engine Material on LIBERA FX's own box of one metre (#380), of a particle and of a Direct Draw:
//                                              the particles' must look like world-{cpu,gpu}-model
//   shape-live-{cpu,direct,gpu}.lfxp           that box while it changes (MaterialParameterFixtures.LiveShapes.cs, #380)
//   shape-model-{cpu,direct,gpu}.lfxp          copies of the engine's own cube, twisted (MaterialParameterFixtures.ModelShapes.cs, #192)
//   engine-*.lfxp                              a Procedural Material on an Engine Model (MaterialParameterFixtures.EngineModels.cs, #380)
//   color-{cpu,gpu}-{sprite,model}.lfxp        a Procedural Material whose colour is its Particle Color, on red particles that
//                                              the Render Graph draws white: white where the node gives the draw's colour after
//                                              the Render Graph (the rule), red where it gives the particle's own
//   color-{cpu,gpu}-metaball.lfxp              the same on a surface (#337)
//   values-{cpu,gpu}-{sprite,model}.lfxp       a Procedural Material that shows (normalized age, random, a link to Custom 0 = 0.5) of its
//                                              particle; the normalized age is the height over the effect / 4 (#337).
//                                              The material is a copy made in the editor (#527), also in values-*-chain
//   {values,color,tile}-*-{chain,trail,ribbon}.lfxp   the same on ribbons (MaterialParameterFixtures.Ribbons.cs, #341)
//   metaball.lfxp                              a GPU metaball with an Engine Material: a renderer that cannot pass parameters
//   surface-*.lfxp                             how a material blends (MaterialParameterFixtures.Surfaces.cs, #342)
//   light-*.lfxp                               one linear light through every draw (MaterialParameterFixtures.Light.cs, #421)
//   project.lfxsettings                        the project's list: Heat 32 (nothing passes it: an instance holds its default
//                                              (0.25, 0.5, 0.75, 1)), Glow 36, Rim 40 with the default (0.5, 1, 0, 1)
//   unreal/, unity/, godot/                    the project's shader files, as LiberaFxConverter parameters writes them
// World x and y are effect space (metres, Y up), so effects of one template at different places show different values.
internal static partial class MaterialParameterFixtures
{
    public const string MaterialPath = "/Game/LiberaTests/M_Parameters";
    public static readonly string[] Renderers = ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model"];

    public static MaterialParameterList Project { get; } = new MaterialParameterList("studio", [])
        .Append(new("Heat", "Heat haze", ["a", "b", "c", "d"], [0.25f, 0.5f, 0.75f, 1]))
        .Append(new("Glow", "Edge glow", ["red", "green", "blue", "strength"]))
        .Append(new("Rim", "Rim light", ["width", "power"], [0.5f, 1, 0, 1]));

    internal const string WorldPorts = "libera.params/WorldOffset, libera.params/WorldDirection";
    /// <summary>A place in world effect space; the engine checks know it. Its three numbers differ, so a wrong axis shows.</summary>
    private static readonly double[] WorldMarker = [-0.5, 3.5, 1.5];

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Material parameter fixtures: " + message);
    }

    internal static T With<T>(MaterialParameterList list, Func<T> action)
    {
        var saved = MaterialParameterList.Current;
        MaterialParameterList.Current = list;
        try { return action(); }
        finally { MaterialParameterList.Current = saved; }
    }

    public static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        ProjectSettingsFile.Save(Path.Combine(directory, "project.lfxsettings"),
            ProjectSettings.Empty with { Owner = Project.Owner, MaterialParameters = Project.Parameters });
        foreach (var engine in Enum.GetValues<MaterialParameterEngine>())
            MaterialParameterFiles.Write(Project, engine, Path.Combine(directory, engine.ToString().ToLowerInvariant()), verify: false);
        foreach (var renderer in Renderers)
        {
            File.WriteAllBytes(Path.Combine(directory, $"parameters-{renderer}.lfxp"), SpawnableGroupPackageBinary.Serialize(Package(renderer, true)));
            File.WriteAllBytes(Path.Combine(directory, $"plain-{renderer}.lfxp"), SpawnableGroupPackageBinary.Serialize(Package(renderer, false)));
        }
        foreach (var renderer in new[] { "cpu-model", "gpu-model" })
            File.WriteAllBytes(Path.Combine(directory, $"glow-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(With(Project, () => SpawnableGroupPackage.Compile(Graph(renderer, "studio.params/Glow")))));
        foreach (var renderer in Renderers)
            File.WriteAllBytes(Path.Combine(directory, $"world-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(renderer == "gpu-model" ? WithShadows(Graph(renderer, WorldPorts)) : Graph(renderer, WorldPorts))));
        foreach (var renderer in Shapes)
            File.WriteAllBytes(Path.Combine(directory, $"world-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ShapeGraph(renderer, WorldPorts))));
        WriteLiveShapes(directory);
        WriteModelShapes(directory);
        WriteEngineModels(directory);
        foreach (var renderer in Renderers.Concat(["cpu-metaball", "gpu-metaball"]))
            File.WriteAllBytes(Path.Combine(directory, $"color-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleColorGraph(renderer))));
        foreach (var renderer in Renderers)
            File.WriteAllBytes(Path.Combine(directory, $"values-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(CopiedMaterialTests.Copied(ValuesGraph(renderer)))));
        WriteSurfaces(directory);
        WriteLight(directory);
        WriteRibbons(directory);
        File.WriteAllBytes(Path.Combine(directory, "plain-direct-sprite.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DirectSprite())));
        File.WriteAllBytes(Path.Combine(directory, "metaball.lfxp"), EffectBinary.Compile(MetaballRendererTests.GpuEngineMaterialSample()));
        Console.WriteLine($"Material parameter fixtures written to {directory}.");
    }

    internal static SpawnableGroupPackage Package(string renderer, bool parameters) =>
        With(Project, () => SpawnableGroupPackage.Compile(Graph(renderer, parameters)));

    /// <summary>The renderer's package entry (cpuParticles[0] or rendererBindings[0]).</summary>
    internal static JsonElement Entry(string renderer, bool parameters) => Entry(renderer, Package(renderer, parameters));

    private static JsonElement Entry(string renderer, SpawnableGroupPackage package) =>
        renderer.StartsWith("gpu", StringComparison.Ordinal)
            ? JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0]
            : JsonDocument.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration)).RootElement.GetProperty("cpuParticles")[0];

    internal static GraphSnapshot Graph(string renderer, bool parameters) => Graph(renderer, !parameters ? ""
        : (renderer.EndsWith("model", StringComparison.Ordinal) ? "libera.params/ParticleTime, " : "") + "studio.params/Glow, studio.params/Rim");

    private static GraphSnapshot Graph(string renderer, string names)
    {
        var model = renderer.EndsWith("model", StringComparison.Ordinal);
        var (system, materialPin, modelPin) = renderer.StartsWith("gpu", StringComparison.Ordinal) ? Gpu(model, names) : Cpu(model, names);
        var owner = Node("OwnerMatrix");
        var material = Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters", [])])));
        var nodes = new List<GraphNodeSnapshot> { owner, material, system };
        var edges = new List<GraphConnectionSnapshot> { new(owner.Id, system.Id, "drawMatrix", "value"), new(material.Id, system.Id, materialPin, "value") };
        if (modelPin is not null)
        {
            var cube = Node("EngineModel", Parameter("assetPath", "string", DirectDrawTests.Cube));
            nodes.Add(cube);
            edges.Add(new(cube.Id, system.Id, modelPin, "value"));
        }
        return RibbonTestGraphs.Direct(new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false });
    }

    /// <summary>A GPU emitter whose sprites have the Engine Material with both of the project's parameters, for timings.</summary>
    internal static GraphSnapshot GpuSprites(GraphNodeSnapshot gpu)
    {
        (gpu, var pin) = GpuRenderGraph.RendererPin(gpu);
        gpu = Changed(gpu, GpuRenderGraph.IsRenderer, node => Parameterized(node, "studio.params/Glow, studio.params/Rim"));
        var material = Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters", [])])));
        return new([gpu, material], [new(material.Id, gpu.Id, pin, "value")]);
    }

    private static readonly string[] Shapes = ["cpu-shape", "direct-shape", "gpu-shape"];

    /// <summary>A Procedural Model that is a box of one metre around its pivot, like the engines' cube.</summary>
    internal static GraphNodeSnapshot BoxModel() => ProceduralGraph.WithRecipe(Node("ProceduralModel"), new ProceduralRecipe { Shape = Box, SegmentsU = 1, SegmentsV = 1 });

    /// <summary>A Procedural Model that is a square of one metre. It stands, and faces along Z.</summary>
    internal static GraphNodeSnapshot SquareModel() => ProceduralGraph.WithRecipe(Node("ProceduralModel"), new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Plane") });

    /// <summary>#380 an Engine Material on a Procedural Model (a box when shape is null): a particle's, as Graph("{cpu,gpu}-model") has it,
    /// or one Direct Draw. slot: the material slot of the Engine Material.</summary>
    internal static GraphSnapshot ShapeGraph(string renderer, string names, int slot = 0, GraphNodeSnapshot? material = null,
        GraphNodeSnapshot? shape = null, GraphSnapshot? wires = null, bool white = false)
    {
        GraphNodeSnapshot system;
        string materialPin;
        string? modelPin;
        if (renderer.StartsWith("direct", StringComparison.Ordinal))
        {
            var child = DirectDrawSchema.CreateModelChild(out var model, out materialPin);
            modelPin = model;
            system = Changed(Node("DirectDraw") with { ChildGraph = child }, CpuParticleSchema.IsRenderer, node => Parameterized(node, names));
        }
        else (system, materialPin, modelPin) = renderer.StartsWith("gpu", StringComparison.Ordinal) ? Gpu(true, names) : Cpu(true, names);
        // The particles are black, and a Procedural Material is multiplied by the colour after the Render Graph.
        if (white && renderer.StartsWith("cpu", StringComparison.Ordinal)) system = Changed(system, CpuParticleSchema.IsRenderer, White);
        if (white && renderer.StartsWith("gpu", StringComparison.Ordinal)) system = Changed(system, GpuRenderGraph.IsRenderer, White);
        var owner = Node("OwnerMatrix");
        material ??= Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(slot, MaterialPath, "M_Parameters", [])])));
        shape ??= BoxModel();
        return RibbonTestGraphs.Direct(new GraphSnapshot([owner, material, shape, system, .. wires?.Nodes ?? []],
        [
            new(owner.Id, system.Id, "drawMatrix", "value"), new(material.Id, system.Id, materialPin, "value"), new(shape.Id, system.Id, modelPin!, "value"),
            .. wires?.Connections ?? []
        ]) { AutoDestroyWhenIdle = false });
    }

    /// <summary>A Direct Draw sprite of one metre with the Engine Material (#344: lit beside the particles' sprites).</summary>
    private static GraphSnapshot DirectSprite()
    {
        var owner = Node("OwnerMatrix");
        var material = Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters", [])])));
        var child = DirectDrawSchema.CreateChild();
        var pin = CpuParticleSchema.PortId(child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial").Id);
        var draw = Node("DirectDraw") with { ChildGraph = child };
        return new GraphSnapshot([owner, material, draw], [new(owner.Id, draw.Id, "drawMatrix", "value"), new(material.Id, draw.Id, pin, "value")])
            { AutoDestroyWhenIdle = false };
    }

    private static GraphSnapshot ParticleColorGraph(string renderer) => RendererGraph(renderer,
        new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(37, 0)], OutputRegister = 1 });

    /// <summary>The Float attribute that the CPU particles here have; the GPU ones name theirs so on ribbons.</summary>
    internal const string Custom = "Custom0";

    private static GraphSnapshot ValuesGraph(string renderer)
    {
        var recipe = ParticleValues();
        return RendererGraph(renderer, recipe, renderer.StartsWith("gpu", StringComparison.Ordinal) ? Link(recipe, GpuAttribute(Look), 0, "Y") : Link(recipe, ParticleAttributeFixtures.Pin(Custom), 0));
    }

    // #225: what the GPU Particle declares beside the fixed attributes: the colour its Render Graph reads by name, and the
    // value a material link reads (its Y lane, so that a wrong word shows).
    private static readonly AttributeDeclaration Look = new("Look", GpuType.Float3), Tint = new("Tint", GpuType.Float4),
        Flag = new("Flag", GpuType.Bool), Count = new("Count", GpuType.Int);
    private static string GpuAttribute(AttributeDeclaration attribute) => ParticleMaterialBindings.GpuAttribute(attribute);

    private static Func<GraphNodeSnapshot, GraphNodeSnapshot> Link(ProceduralRecipe recipe, string attribute, int slot, string components = "X") => node => node with
    {
        Parameters = [.. node.Parameters ?? [], new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
            [new(recipe.Operations.Single(op => op.Kind == 38).Id, attribute, slot, components)]))]
    };

    /// <summary>(normalized age, random, the material's parameter, 1).</summary>
    private static ProceduralRecipe ParticleValues()
    {
        var compose = ProceduralResourceSchema.CreatePixel(42, 1);
        compose.Values[0] = 3;
        compose.Values[1] = 4;
        return new ProceduralRecipe
        {
            Operations = [ProceduralResourceSchema.CreatePixel(33, 0), ProceduralResourceSchema.CreatePixel(36, 0),
                ProceduralResourceSchema.CreatePixel(38, 0), ProceduralResourceSchema.CreatePixel(1, 0), compose with { InputB = 2 }],
            OutputRegister = 5
        };
    }

    internal static GraphSnapshot RendererGraph(string renderer, ProceduralRecipe recipe, Func<GraphNodeSnapshot, GraphNodeSnapshot>? card = null)
    {
        var model = renderer.EndsWith("model", StringComparison.Ordinal);
        var metaball = renderer.EndsWith("metaball", StringComparison.Ordinal);
        var (system, materialPin, modelPin) = renderer.StartsWith("gpu", StringComparison.Ordinal)
            ? Gpu(model, "", red: 1, metaball) : Cpu(model, "", red: 1, metaball);
        Func<GraphNodeKind, bool> which = renderer.StartsWith("gpu", StringComparison.Ordinal) ? GpuRenderGraph.IsRenderer : CpuParticleSchema.IsRenderer;
        system = Changed(system, which, node => card is null ? White(node) : card(White(node)));
        var material = ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var owner = Node("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { owner, material, system };
        var edges = new List<GraphConnectionSnapshot> { new(owner.Id, system.Id, "drawMatrix", "value"), new(material.Id, system.Id, materialPin, "value") };
        if (modelPin is not null)
        {
            var shape = SquareModel();
            nodes.Add(shape);
            edges.Add(new(shape.Id, system.Id, modelPin, "value"));
        }
        return RibbonTestGraphs.Direct(new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false });
    }

    /// <summary>White from the Render Graph: a constant on CPU cards, the named attribute Tint on GPU cards (#225).</summary>
    private static GraphNodeSnapshot White(GraphNodeSnapshot renderer)
    {
        if (!GpuRenderGraph.IsRenderer(renderer.Kind))
            return Constant(renderer, "color", Node("Color", Parameter("value", "color", new double[] { 1, 1, 1, 1 })));
        var tint = Node(RenderGraphSchema.ParticleCustomKind) with { Parameters = RenderParticleCustomSchema.Choose(null, Tint.Id, Tint.Type) };
        var color = Node("Vector4ToColor");
        renderer = Constant(renderer, "color", color);
        var graph = renderer.ChildGraph!;
        return renderer with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes, tint], Connections = [.. graph.Connections, new(tint.Id, color.Id, "a", "value")]
        } };
    }

    /// <summary>The renderer with one output of its Render Graph wired to a constant.</summary>
    private static GraphNodeSnapshot Constant(GraphNodeSnapshot renderer, string port, GraphNodeSnapshot value)
    {
        renderer = RenderGraphSchema.WithDefault(renderer);
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, value],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != port), new(value.Id, output.Id, port, null)]
            }
        };
    }

    // Glow from the particle's place in its effect (positions in a Render Graph are the effect's own).
    private static GraphNodeSnapshot Parameterized(GraphNodeSnapshot renderer, string names)
    {
        if (names.Length == 0) return renderer;
        renderer = RenderGraphSchema.WithDefault(renderer);
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = Node(RenderGraphSchema.ParticleKind);
        if (names == WorldPorts)
        {
            var marker = Node("FloatX3", Parameter("value", "vector3", WorldMarker));
            var way = Node("SubtractVector3");
            return renderer with
            {
                // The marker is in the fixed box of a GPU renderer whose effect is turned and scaled by a half.
                Parameters = !GpuRenderGraph.IsRenderer(renderer.Kind) ? renderer.Parameters
                    : [.. (renderer.Parameters ?? []).Where(item => item.Id != RendererBounds.ExtentParameterId),
                        Parameter(RendererBounds.ExtentParameterId, "vector3", new double[] { 12, 12, 12 })],
                ChildGraph = graph with
                {
                    Nodes = [.. graph.Nodes.Select(node => node.Id != output.Id ? node : node with
                        { Parameters = [.. node.Parameters!, Parameter(MaterialParameterPins.Parameter, "string", names)] }), particle, marker, way],
                    Connections = [.. graph.Connections, new(marker.Id, way.Id, "a", null), new(particle.Id, way.Id, "b", "position"),
                        .. new[] { "WorldOffset", "WorldDirection" }.Select(name => new GraphConnectionSnapshot(way.Id, output.Id,
                            MaterialParameterPins.PinId("libera.params/" + name), null))]
                }
            };
        }
        var lanes = Node("BreakVector3");
        var x = Node("Multiply", Parameter("b", "float", 0.125));
        var centred = Node("Add", Parameter("b", "float", 0.5));
        var y = Node("Multiply", Parameter("b", "float", 0.125));
        var glow = Node("ComposeVector4", Parameter("a", "float", 0.75));
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes.Select(node => node.Id != output.Id ? node : node with
                    { Parameters = [.. node.Parameters!, Parameter(MaterialParameterPins.Parameter, "string", names)] }), particle, lanes, x, centred, y, glow],
                Connections = [.. graph.Connections, new(particle.Id, lanes.Id, "a", "position"), new(lanes.Id, x.Id, "a", "x"),
                    new(x.Id, centred.Id, "a", null), new(lanes.Id, y.Id, "a", "y"), new(centred.Id, glow.Id, "r", null),
                    new(y.Id, glow.Id, "g", null), new(glow.Id, output.Id, MaterialParameterPins.PinId("studio.params/Glow"), "value")]
            }
        };
    }

    private static (GraphNodeSnapshot System, string Material, string? Model) Gpu(bool model, string names, int red = 0, bool metaball = false, bool clock = false)
    {
        var program = new GpuEditorState().Program;
        var flow = program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        List<AttributeDeclaration> attributes = [.. program.Attributes, new(Custom, GpuType.Float), Look, Tint, Flag, Count];
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var state = new GpuEditorState() with
        {
            Program = program with
            {
                Capacity = 8, InitialBurst = null, SpawnRate = 1, Attributes = attributes,
                Flow = [.. program.Flow.Select(item => item.Id == flow.Id ? item with { Resource = null } : item)],
                Kernels =
                [
                    GpuDsl.Compile($"""
                        @Position = float3(0, 0, 0);
                        @Velocity = float3(0, 1, 0);
                        @Lifetime = 4;
                        @Size = float2(0.4, 0.4);
                        @Color = float4({red}, 0, 0, 1);
                        @Custom0 = {(clock ? "particleId * 0.1 + 0.1" : "0.5")};
                        @Look = float3(0, 0.5, 1);
                        @Tint = float4(1, 1, 1, 1);
                        @Flag = true;
                        @Count = 3i;
                        """, "spawn", KernelStage.Spawn, options: options),
                    GpuDsl.Compile("@Position += @Velocity * dt;", "update", KernelStage.Update, options: options)
                ]
            }
        };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: metaball ? GpuSpriteRenderer.Metaball : model ? GpuSpriteRenderer.Model : GpuSpriteRenderer.Sprite);
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Parameters", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 1, 0)], [])));
        (gpu, var materialPin) = GpuRenderGraph.RendererPin(gpu);
        var modelPin = model ? GpuRenderGraph.RendererPin(gpu, RendererInputs.ModelPort).Pin : null;
        return (Changed(gpu, GpuRenderGraph.IsRenderer, node => Parameterized(node, names)), materialPin, modelPin);
    }

    private static (GraphNodeSnapshot System, string Material, string? Model) Cpu(bool model, string names, int red = 0, bool metaball = false, bool clock = false)
    {
        var child = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind);
        var input = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial");
        string? modelPin = null;
        if (model)
        {
            // The Direct Draw's Model card with its two pins in place of the particle's sprite card.
            var card = DirectDrawSchema.CreateModelChild(out modelPin, out _);
            input = card.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial");
            child = child with
            {
                Nodes = [.. child.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) is "CpuParticleSpawn" or "CpuParticleUpdate"), .. card.Nodes],
                Connections = card.Connections
            };
        }
        if (metaball)
        {
            var kind = Definition("CpuParticleMetaballRenderer").Kind;
            child = child with { Nodes = [.. child.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind) ? node with { Kind = kind, ChildGraph = null } : node)] };
        }
        var system = Node("CpuParticle", Parameter("rate", "float", 1d), Parameter("burst", "int", 0), Parameter("capacity", "int", 8)) with
        {
            Name = "Parameters", ChildGraph = child
        };
        system = Changed(system, kind => CpuParticleSchema.Name(kind) == "CpuParticleSpawn", stage => stage with { ChildGraph = Spawn(stage.ChildGraph!, red, clock) });
        system = Changed(system, kind => CpuParticleSchema.Name(kind) == "CpuParticleUpdate", stage => Changed(stage,
            kind => CpuParticleSchema.Name(kind) == "CpuParticleIntegrateMotion",
            motion => motion with { Parameters = [Parameter("acceleration", "vector3", new double[] { 0, 0, 0 })] }));
        system = ParticleAttributeFixtures.With(system, (Custom, "Float"));
        return (Changed(system, CpuParticleSchema.IsRenderer, node => Parameterized(node, names)), CpuParticleSchema.PortId(input.Id), modelPin);
    }

    // clock: the attribute Custom0 is the effect's time at birth / 10 (one particle a second: its number tells it, from 1 on the CPU and 0 on the GPU), else 0.5.
    private static GraphSnapshot Spawn(GraphSnapshot stage, int red, bool clock)
    {
        var number = Node("CpuParticleId");
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        (string Pin, GraphNodeSnapshot Node)[] values =
        [
            ("position", Node("FloatX3", Parameter("value", "vector3", new double[] { 0, 0, 0 }))),
            ("velocity", Node("FloatX3", Parameter("value", "vector3", new double[] { 0, 1, 0 }))),
            ("life", Node("Float", Parameter("value", "float", 4d))),
            ("size", Node("FloatX2", Parameter("value", "vector2", new double[] { 0.4, 0.4 }))),
            ("color", Node("Color", Parameter("value", "color", new double[] { red, 0, 0, 1 }))),
            (ParticleAttributeFixtures.Pin(Custom), clock ? Node("Multiply", Parameter("b", "float", 0.1)) : Node("Float", Parameter("value", "float", 0.5)))
        ];
        return stage with
        {
            Nodes = [.. stage.Nodes, .. values.Select(item => item.Node), .. clock ? new[] { number } : []],
            Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != output.Id || values.All(item => item.Pin != edge.TargetPortId)),
                .. values.Select(item => new GraphConnectionSnapshot(item.Node.Id, output.Id, item.Pin, null)),
                .. clock ? new[] { new GraphConnectionSnapshot(number.Id, values[^1].Node.Id, "a", "value") } : []]
        };
    }

    private static GraphNodeSnapshot Changed(GraphNodeSnapshot owner, Func<GraphNodeKind, bool> which, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) =>
        owner with { ChildGraph = owner.ChildGraph! with { Nodes = owner.ChildGraph.Nodes.Select(node => which(node.Kind) ? change(node) : node).ToArray() } };

    private static GraphNodeDefinition Definition(string name) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name);

    private static NodeParameterSnapshot Parameter(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }

    // .NET side: the package entries, the pins and what is refused.
    public static void Run()
    {
        foreach (var renderer in Renderers)
        {
            var entry = Entry(renderer, true);
            var list = entry.GetProperty("materialParameters").EnumerateArray().ToArray();
            var model = renderer.EndsWith("model", StringComparison.Ordinal);
            var names = list.Select(item => item.GetProperty("name").GetString()).ToArray();
            Require(names.SequenceEqual((model ? new[] { "libera.params/ParticleTime" } : []).Concat(["studio.params/Heat", "studio.params/Glow", "studio.params/Rim"])),
                renderer + ": " + string.Join(", ", names));
            Require(list[^3].GetProperty("channel").GetInt32() == 32 && !list[^3].TryGetProperty("offset", out _) &&
                list[^3].GetProperty("default")[1].GetSingle() == 0.5f, renderer + ": a lower parameter nothing passes holds its default");
            Require(list[^2].GetProperty("channel").GetInt32() == 36 && list[^1].GetProperty("channel").GetInt32() == 40, renderer + ": channels follow the list");
            var start = model ? 19 : 15;
            Require(list.Where(item => item.TryGetProperty("offset", out _)).Select(item => item.GetProperty("offset").GetInt32())
                .SequenceEqual(model ? [start, start + 4, start + 8] : [start, start + 4]), renderer + ": the parameters follow the contract's outputs");
            if (renderer.StartsWith("cpu", StringComparison.Ordinal))
                Require(entry.TryGetProperty("gpuRenderGraph", out var gpu) && gpu.GetProperty("stride").GetInt32() == (model ? 31 : 23),
                    renderer + ": the GPU chain's output row has the parameters too" + (entry.TryGetProperty("gpuRenderFallback", out var why) ? ": " + why : ""));
            Require(!Entry(renderer, false).TryGetProperty("materialParameters", out _), renderer + ": nothing is written without parameters");
        }
        ShippedFiles();
        ModelValues();
        WorldPortEntries();
        // Refusals name the parameter.
        Refused(MaterialParameterList.Current with { Owner = "other" }, "cpu-sprite", "studio.params/Glow");
        Refused(Project.Retire("Glow"), "gpu-model", "studio.params/Glow");
        var sprite = Renamed("cpu-sprite", "libera.params/ParticleTime");
        Refused(Project, sprite, "always gets 'libera.params/ParticleTime'");
        Refused(Project, Renamed("cpu-model", "libera.params/FlipbookTime"), "only a Sprite Renderer");
        Refused(Project, Renamed("cpu-model", "studio.params/Rim, studio.params/Rim"), "twice");
        // The pin of a name the list lacks stays in the editor, so its wire does too.
        var output = Renamed("cpu-sprite", "studio.params/Gone").Nodes.SelectMany(node => node.ChildGraph?.Nodes ?? []).SelectMany(node => node.ChildGraph?.Nodes ?? [])
            .Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        Require(RenderGraphSchema.Effective(GraphNodeDefinition.Find(output.Kind)!, output.Parameters).InputPorts!.Any(port => port.Id == "param_Gone"),
            "an unknown name keeps its pin");
        Require(LiberaMaterialParameters.Items.Select(item => item.Channel).SequenceEqual([0, 4, 8, 12, 16, 24, 28]),
            "LIBERA FX's own list is channels 0-19 and the two world ports");
    }

    // #375: the two ports are Float3 pins at their own channels, on every renderer that passes parameters; a Procedural Material reads none.
    private static void WorldPortEntries()
    {
        foreach (var renderer in Renderers)
        {
            var graph = Graph(renderer, WorldPorts);
            var package = SpawnableGroupPackage.Compile(graph);
            var gpu = renderer.StartsWith("gpu", StringComparison.Ordinal);
            var entry = gpu
                ? JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0]
                : JsonDocument.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration)).RootElement.GetProperty("cpuParticles")[0];
            var list = entry.GetProperty("materialParameters").EnumerateArray().Where(item => item.TryGetProperty("offset", out _)).ToArray();
            Require(list.Select(item => (item.GetProperty("name").GetString(), item.GetProperty("channel").GetInt32()))
                .SequenceEqual([("libera.params/WorldOffset", 24), ("libera.params/WorldDirection", 28)]), renderer + ": the world ports are at their channels");
            var output = graph.Nodes.SelectMany(node => node.ChildGraph?.Nodes ?? []).SelectMany(node => node.ChildGraph?.Nodes ?? [])
                .Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            foreach (var pin in new[] { "libera_WorldOffset", "libera_WorldDirection" })
                Require(RenderGraphSchema.Effective(GraphNodeDefinition.Find(output.Kind)!, output.Parameters).InputPorts!.Single(port => port.Id == pin).PortType == GraphNodeDefinition.Find(new("FloatX3"))!.PortType,
                    renderer + ": " + pin + " is a Float3 pin");
        }
    }

    // #337: a Model Renderer passes what its Procedural Material reads of a particle, and nothing else.
    private static void ModelValues()
    {
        JsonElement? Passed(string renderer, GraphSnapshot graph)
        {
            var package = SpawnableGroupPackage.Compile(graph);
            var entry = renderer.StartsWith("gpu", StringComparison.Ordinal)
                ? JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0]
                : JsonDocument.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration)).RootElement.GetProperty("cpuParticles")[0];
            return entry.TryGetProperty("materialParameters", out var list) ? list : null;
        }
        // What the renderer's own copy of its material reads, and what the renderer passes.
        static string Read(GraphSnapshot graph)
        {
            var package = SpawnableGroupPackage.Compile(graph);
            var binding = JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
            var material = JsonDocument.Parse(package.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Single(item => item.GetProperty("nodeId").GetGuid() == binding.GetProperty("proceduralMaterial").GetGuid());
            return string.Join(",", PixelProgramCompilerTests.ParticleParam(material.GetProperty("definition").GetBytesFromBase64())) + ";" +
                Convert.ToHexString(binding.GetProperty("renderGraph").GetProperty("base64").GetBytesFromBase64().AsSpan(48)); // the header has the program's id
        }
        static string Names(JsonElement? list) => list is null ? "" : string.Join(",", list.Value.EnumerateArray()
            .Where(item => item.TryGetProperty("offset", out _)).Select(item => item.GetProperty("name").GetString()!["libera.params/".Length..]));
        var color = new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(37, 0)], OutputRegister = 1 };
        var link = new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(38, 0)], OutputRegister = 1 };
        foreach (var side in new[] { "cpu", "gpu" })
        {
            string Of(GraphSnapshot graph) => Names(Passed(side + "-model", graph));
            Require(Of(ValuesGraph(side + "-model")) == "FlipbookCurrent,ParticleTime", side + " model passes its time and custom lanes: " + Of(ValuesGraph(side + "-model")));
            Require(Passed(side + "-model", RendererGraph(side + "-model", color)) is null, side + " model passes nothing for a material that reads the colour only");
            if (side == "cpu") Refused(MaterialParameterList.Current, RendererGraph(side + "-model", link), "has no link, and the CPU particle gives no value");
            Require(Passed(side + "-sprite", ValuesGraph(side + "-sprite")) is null, side + " sprite has the values without parameters");
            Require(Of(RendererGraph(side + "-model", link, Link(link, "Age", 0))) == "ParticleTime", side + " model: a link to Age");
            Require(Of(RendererGraph(side + "-model", link, Link(link, side == "cpu" ? ParticleAttributeFixtures.Pin(Custom) : GpuAttribute(Look), 0))) == "FlipbookCurrent", side + " model: a link to a custom value");
        }
        // #380: an Engine Material on a Procedural Model draws, with its parameters; the model has one slot.
        foreach (var renderer in Shapes)
        {
            var package = SpawnableGroupPackage.Compile(ShapeGraph(renderer, WorldPorts));
            var gpu = renderer.StartsWith("gpu", StringComparison.Ordinal);
            var entry = gpu
                ? JsonDocument.Parse(package.RootGpuPrograms).RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0]
                : JsonDocument.Parse(Encoding.UTF8.GetString(package.RootRenderConfiguration)).RootElement.GetProperty("cpuParticles")[0];
            Require(entry.TryGetProperty("proceduralModel", out var shape) && shape.ValueKind == JsonValueKind.String &&
                (gpu ? entry.GetProperty("model") : entry).GetProperty("materials")[0].GetProperty("path").GetString() == MaterialPath, renderer + ": the shape and its Engine Material");
            Require(entry.GetProperty("materialParameters").GetArrayLength() > 0, renderer + ": the material's parameters are passed");
            Refused(MaterialParameterList.Current, ShapeGraph(renderer, "", slot: 1), "has one material slot");
        }
        EngineModelEntries();
        LiveShapeEntries();
        ModelShapeEntries();
        // #225: a GPU renderer's link names an attribute; a number is refused.
        foreach (var renderer in new[] { "gpu-model", "gpu-sprite" })
        {
            Refused(MaterialParameterList.Current, RendererGraph(renderer, link, Link(link, "Custom", 0)), "Choose the attribute by its name");
            Refused(MaterialParameterList.Current, RendererGraph(renderer, link, Link(link, GpuAttribute(new("Gone", GpuType.Float)), 0)), "was removed");
        }
        foreach (var renderer in new[] { "cpu-model", "cpu-sprite" }) // #359: and a CPU renderer's
        {
            Refused(MaterialParameterList.Current, RendererGraph(renderer, link, Link(link, "Custom", 0)), "Choose the attribute by its name");
            Refused(MaterialParameterList.Current, RendererGraph(renderer, link, Link(link, ParticleAttributeFixtures.Pin("Gone"), 0)), "does not have");
        }
        // Without a link it reads the attribute of its own name, exactly as with a link to it; a name or a number of values that no
        // attribute has is refused, on a surface every one.
        ProceduralRecipe Named(string name, int width) => new()
            { Operations = [ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = name, ParameterWidth = width }], OutputRegister = 1 };
        foreach (var renderer in new[] { "gpu-model", "gpu-sprite" })
        {
            var tint = Named("Tint", 4);
            Require(Read(RendererGraph(renderer, tint)) == Read(RendererGraph(renderer, tint, Link(tint, GpuAttribute(Tint), 0, "XYZW"))) &&
                Read(RendererGraph(renderer, tint)) != Read(RendererGraph(renderer, tint, Link(tint, GpuAttribute(Tint), 0, "XYZZ"))), renderer + ": a parameter without a link reads the attribute of its name");
            Refused(MaterialParameterList.Current, RendererGraph(renderer, link), "no attribute of that name");
            Read(RendererGraph(renderer, tint with { Operations = [.. tint.Operations, ProceduralResourceSchema.CreatePixel(38, 0)] })); // no pixel reads the second one
            Refused(MaterialParameterList.Current, RendererGraph(renderer, Named("Look", 2)), "'Look' with 3 values");
        }
        Refused(MaterialParameterList.Current, RendererGraph("gpu-metaball", Named("Tint", 4)), "has no value on a Metaball Renderer");
        Require(Names(Passed("gpu-model", RendererGraph("gpu-model", link, Link(link, GpuAttribute(Flag), 0)))) == "FlipbookCurrent", "gpu model: a link to a Bool");
        Refused(MaterialParameterList.Current, RendererGraph("gpu-model", link, Link(link, GpuAttribute(Count), 0)), "cannot pass the whole number 'Count'");
        Passed("gpu-sprite", RendererGraph("gpu-sprite", link, Link(link, GpuAttribute(Count), 0))); // a sprite's shader decodes it
    }

    // The plugins' own files are what the generator writes (LiberaFxConverter parameters --libera).
    private static void ShippedFiles()
    {
        var integrations = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Plugins");
        foreach (var (engine, folder) in new[] { (MaterialParameterEngine.Unity, "Unity/Runtime/LiberaParams"), (MaterialParameterEngine.Unreal, "Unreal/LiberaRuntimeForUnreal/Shaders/Public/LiberaParams"),
            (MaterialParameterEngine.Godot, "Godot/shaders/params") })
        {
            var stale = MaterialParameterFiles.Write(LiberaMaterialParameters.List, engine, Path.Combine(integrations, folder), verify: true);
            Require(stale.Count == 0, $"{string.Join(", ", stale)}: run LiberaFxConverter parameters --libera --plugin {engine.ToString().ToLowerInvariant()} --outdir {folder}");
        }
        // The Unity sub graph picks by name from both lists; an entry the list lacks falls back to the first, which is magenta.
        var graph = MaterialParameterFiles.Generate(Project, MaterialParameterEngine.Unity).Single(file => file.Name.EndsWith(".shadersubgraph", StringComparison.Ordinal)).Text;
        foreach (var name in new[] { MaterialParameterFiles.UnityNoParameter, "libera.params/ParticleTime", "studio.params/Rim" })
            Require(graph.Contains($"\"displayName\": \"{name}\"", StringComparison.Ordinal), "the Unity sub graph offers " + name);
    }

    private static GraphSnapshot Renamed(string renderer, string names)
    {
        var graph = With(Project, () => Graph(renderer, true));
        GraphNodeSnapshot Change(GraphNodeSnapshot node) => node.Kind.Value == RenderGraphSchema.OutputKind
            ? node with { Parameters = node.Parameters!.Select(item => item.Id == MaterialParameterPins.Parameter ? Parameter(item.Id, "string", names) : item).ToArray() }
            : node.ChildGraph is { } child
                ? node with { ChildGraph = child with { Nodes = child.Nodes.Select(Change).ToArray(), Connections = child.Connections.Where(edge => edge.TargetPortId != "param_Glow").ToArray() } }
                : node;
        return graph with { Nodes = graph.Nodes.Select(Change).ToArray() };
    }

    private static void Refused(MaterialParameterList list, string renderer, string part) =>
        Refused(list, With(Project, () => Graph(renderer, true)), part);

    private static void Refused(MaterialParameterList list, GraphSnapshot graph, string part)
    {
        try { With(list, () => SpawnableGroupPackage.Compile(graph)); }
        catch (Exception error) when (error is InvalidDataException || error.InnerException is InvalidDataException)
        {
            Require(error.ToString().Contains(part, StringComparison.Ordinal), $"the refusal names '{part}': {error.Message}");
            return;
        }
        Require(false, $"compiling must be refused ({part})");
    }
}
