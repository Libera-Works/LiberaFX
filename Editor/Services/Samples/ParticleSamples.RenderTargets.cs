using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    public const string DistortionSlot = "Distortion";
    private const double TrailFadeRate = 1.5;

    // #132 Render targets (docs/site/render-targets.md): a shock-wave ring drawn into the Distortion slot. A CPU
    // particle spawns one quad every two seconds; its Render Graph grows the quad and fades its alpha over its life,
    // and the builtin:distortion-ring material writes the ring's screen offset (times alpha) into the slot.
    private static GraphSnapshot DistortionShockwave()
    {
        var root = new Builder();
        var child = CpuParticleSchema.CreateChild(new GraphNodeKind("CpuParticle"));
        child = child with
        {
            Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
            {
                "CpuParticleSpawn" => node with { ChildGraph = StillSpawn(node.ChildGraph!, life: 1.2) },
                "CpuParticleUpdate" => node with { ChildGraph = WithoutGravity(node.ChildGraph!) },
                "CpuParticleSpriteDraw" => SlotRenderer(node with { ChildGraph = GrowingRing(node.ChildGraph!) }, DistortionSlot, null, 0),
                _ => node
            }).ToArray()
        };
        var material = child.Nodes.Single(node => CpuParticleSchema.IsRendererInput(node.Kind));
        var particle = root.AddChild("CpuParticle", "Shock wave", child,
            ("capacity", "int", 8), ("burst", "int", 1), ("rate", "float", 0.5));
        var ring = root.AddProcedural("ProceduralMaterial", "Distortion Ring (built-in)",
            ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset));
        root.Wire(ring, particle, CpuParticleSchema.PortId(material.Id), "value");
        root.Comment("Distortion Shockwave: one quad every two seconds under the Render Texture target \"Distortion\". " +
            "Its Render Graph grows the quad from 0.5 m to 6.5 m and fades its alpha from 1 to 0 over its 1.2 s life; the " +
            "Distortion Ring material writes the ring's screen offset times that alpha into the slot, and the distortion " +
            "composite bends the picture. Change Radius, Width and Strength on the material to reshape the ring.");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // #132: a fading distortion trail. A quad orbits the owner and draws the ring into the Distortion slot every frame;
    // a view-covering quad, drawn first in the slot with Slot blend Multiply, scales what is already there by
    // exp(-rate × Δt). With the slot's Clear set to InUse the old offsets stay and fade out, leaving a trail.
    private static GraphSnapshot DistortionTrailFade()
    {
        var root = new Builder();
        var delta = root.Add("DeltaTime", "Delta Time");
        var exponent = root.Add("Multiply", "-rate × Δt", ("b", "float", -TrailFadeRate));
        root.Wire(delta, exponent, "a", "value");
        var factor = root.Add("Exp", "Fade factor exp(-rate × Δt)");
        root.Wire(exponent, factor, "a");
        var deposit = root.Add("Subtract", "New share 1 - factor", ("a", "float", 1d));
        root.Wire(factor, deposit, "b", "value");
        var strength = root.Add("Multiply", "Ring strength × new share", ("b", "float", 0.05));
        root.Wire(deposit, strength, "a");

        // The fade quad: a Procedural Material whose Constant (R, G, B, A) all take the factor, mapped to RGBA.
        var constant = new Guid("5f1a3c2e-7b84-4d1e-9a3f-1c0b2d4e6f01");
        var fadeRecipe = ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [new() { Id = constant, Kind = 1, Exposed = 0b1111, Values = [1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0] }],
            OutputRegister = 1,
            OutputChannels = [new() { Register = 1, Channel = 0 }, new() { Register = 1, Channel = 1 },
                new() { Register = 1, Channel = 2 }, new() { Register = 1, Channel = 3 }]
        };
        var fadeMaterial = root.AddProcedural("ProceduralMaterial", "Fade factor material", fadeRecipe);
        for (var channel = 0; channel < 4; channel++)
            root.Wire(factor, fadeMaterial, ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(fadeMaterial, constant), channel), "value");
        var fadeChild = DirectDrawSchema.CreateChild();
        fadeChild = fadeChild with
        {
            Nodes = fadeChild.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind)
                ? SlotRenderer(node with { ChildGraph = ViewCoveringQuad(node.ChildGraph!) }, DistortionSlot,
                    RenderTargetSlot.BlendMultiply, 0)
                : node).ToArray()
        };
        var fade = root.AddChild(DirectDrawSchema.KindName, "Fade quad", fadeChild);
        root.Wire(fadeMaterial, fade, DirectDrawSchema.SpriteMaterialPin(fadeChild)!, "value");

        // The trail: a 1.2 m quad orbiting 1 m above the owner (radius 2 m) with the ring, its strength scaled by the new share.
        var trailChild = DirectDrawSchema.CreateChild();
        trailChild = trailChild with
        {
            Nodes = trailChild.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind)
                ? SlotRenderer(node with { ChildGraph = OrbitingQuad(node.ChildGraph!) }, DistortionSlot, null, 1)
                : node).ToArray()
        };
        var trail = root.AddChild(DirectDrawSchema.KindName, "Trail quad", trailChild);
        var ringRecipe = ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset);
        var ringStage = ringRecipe.Operations.Single(op => op.Kind == ProceduralResourceSchema.DistortionRingKind).Id;
        ringRecipe = ringRecipe with
        {
            Operations = ringRecipe.Operations.Select(op => op.Id == ringStage ? op with { Exposed = 1 << 2 } : op).ToArray()
        };
        var ring = root.AddProcedural("ProceduralMaterial", "Distortion Ring (built-in)", ringRecipe);
        root.Wire(strength, ring, ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(ring, ringStage), 2));
        root.Wire(ring, trail, DirectDrawSchema.SpriteMaterialPin(trailChild)!, "value");
        root.Comment("Distortion Trail Fade: set the Distortion slot's Clear to InUse (Settings > Project > Render Targets, and the " +
            "engine's slot list) so the slot keeps last frame's offsets. Fade quad covers the view and draws first in the " +
            "slot with Slot blend Multiply: its material outputs exp(-rate × Δt) (rate 1.5 per second) in R, G, B and A, " +
            "so old offsets fade the same at any frame rate. Trail quad orbits the owner and adds the ring with Strength " +
            "0.05 × (1 - factor), so the trail settles at the same strength at any frame rate. With EveryFrame the slot " +
            "is cleared each frame and the trail is faint.");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The renderer under a Render Texture target, with an optional Slot blend override and its order in the slot.
    private static GraphNodeSnapshot SlotRenderer(GraphNodeSnapshot node, string slot, string? blend, int order)
    {
        string[] replaced = [RenderTargets.ParameterId, RenderTargets.BlendParameterId, DrawOrder.OrderParameterId];
        var parameters = (node.Parameters ?? []).Where(parameter => !replaced.Contains(parameter.Id)).ToList();
        parameters.Add(new(RenderTargets.ParameterId, "string", JsonSerializer.SerializeToElement(slot)));
        if (blend is not null) parameters.Add(new(RenderTargets.BlendParameterId, "string", JsonSerializer.SerializeToElement(blend)));
        parameters.Add(new(DrawOrder.OrderParameterId, "int", JsonSerializer.SerializeToElement(order)));
        return node with { Parameters = parameters };
    }

    // Spawn at the emitter, standing still, with the given life.
    private static GraphSnapshot StillSpawn(GraphSnapshot spawn, double life) => spawn with
    {
        Nodes = spawn.Nodes.Select(node => node.Kind.Value switch
        {
            "FloatX3" => node with { Name = "No velocity", Parameters = [Value("value", "vector3", new double[] { 0, 0, 0 })] },
            "Float" => node with { Name = "Ring life", Parameters = [Value("value", "float", life)] },
            _ => node
        }).ToArray()
    };

    private static GraphSnapshot WithoutGravity(GraphSnapshot update) => update with
    {
        Nodes = update.Nodes.Select(node => node.Kind.Value == "CpuParticleIntegrateMotion"
            ? node with { Parameters = [Value("acceleration", "vector3", new double[] { 0, 0, 0 })] } : node).ToArray()
    };

    private static NodeParameterSnapshot Value(string id, string type, object value) =>
        new(id, type, JsonSerializer.SerializeToElement(value));

    // Edits a renderer's default Render Graph (Render Particle, Render Output; #127: a sprite faces the camera with
    // Facing, so Render View → Matrix Axes are added when a sample needs the camera's axes).
    private sealed class RenderEdit(GraphSnapshot graph)
    {
        private readonly List<GraphNodeSnapshot> _nodes = graph.Nodes.ToList();
        private readonly List<GraphConnectionSnapshot> _edges = graph.Connections.ToList();
        public Guid View => _nodes.SingleOrDefault(node => node.Kind.Value == RenderGraphSchema.ViewKind)?.Id
            ?? Add(RenderGraphSchema.ViewKind, "Render View");
        public Guid Axes
        {
            get
            {
                if (_nodes.SingleOrDefault(node => node.Kind.Value == "MatrixAxes") is { } axes) return axes.Id;
                var view = View;
                var added = Add("MatrixAxes", "Camera axes");
                Wire(view, added, "matrix", "matrix");
                return added;
            }
        }
        public Guid Particle => Find(RenderGraphSchema.ParticleKind);
        public Guid Output => Find(RenderGraphSchema.OutputKind);
        public Guid Find(string kind) => _nodes.Single(node => node.Kind.Value == kind).Id;

        public void SetParameter(Guid node, string id, string type, object value)
        {
            var index = _nodes.FindIndex(item => item.Id == node);
            _nodes[index] = _nodes[index] with
            {
                Parameters = [.. (_nodes[index].Parameters ?? []).Where(item => item.Id != id), Value(id, type, value)]
            };
        }

        public Guid Add(string kind, string name, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
            var id = Guid.NewGuid();
            _nodes.Add(new(id, definition.Kind, name, 240 + _nodes.Count % 4 * 220, 420 + _nodes.Count / 4 * 160,
                definition.PortType, definition.PortCategory,
                Parameters: values.Select(value => Value(value.Id, value.Type, value.Value)).ToArray()));
            return id;
        }

        public void Wire(Guid source, Guid target, string input, string? output = null) => _edges.Add(new(source, target, input, output));

        // Replaces whatever feeds a Render Output pin.
        public void Feed(Guid source, string pin, string? output = null)
        {
            _edges.RemoveAll(edge => edge.TargetNodeId == Output && edge.TargetPortId == pin);
            _edges.Add(new(source, Output, pin, output));
        }

        public GraphSnapshot Graph => graph with { Nodes = _nodes.ToArray(), Connections = _edges.ToArray() };
    }

    // Size 0.5 m + 6 m × normalized age; colour white with alpha 1 - normalized age.
    private static GraphSnapshot GrowingRing(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        var grow = edit.Add("Multiply", "Grow 6 m over the life", ("b", "float", 6d));
        edit.Wire(edit.Particle, grow, "a", "normalizedAge");
        var diameter = edit.Add("Add", "Start at 0.5 m", ("b", "float", 0.5));
        edit.Wire(grow, diameter, "a");
        var size = edit.Add("ScalarToVector2", "Quad size");
        edit.Wire(diameter, size, "a");
        edit.Feed(size, "size");
        var fade = edit.Add("Subtract", "Fade 1 → 0", ("a", "float", 1d));
        edit.Wire(edit.Particle, fade, "b", "normalizedAge");
        var rgba = edit.Add("ComposeVector4", "White, fading alpha", ("r", "float", 1d), ("g", "float", 1d), ("b", "float", 1d));
        edit.Wire(fade, rgba, "a");
        var color = edit.Add("Vector4ToColor", "Ring colour");
        edit.Wire(rgba, color, "a", "value");
        edit.Feed(color, "color");
        return edit.Graph;
    }

    // A quad just past the camera's near plane (twice the near distance, at least 2 cm), facing the camera, and large
    // enough to cover the view: 200 × its distance (any field of view below about 179°) or, for an orthographic
    // camera, twice the view height × aspect.
    private static GraphSnapshot ViewCoveringQuad(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        var projection = edit.Add("BreakVector4", "Projection (mode, fov / height, aspect, near)");
        edit.Wire(edit.View, projection, "a", "projection");
        var twiceNear = edit.Add("Multiply", "Twice the near distance", ("b", "float", 2d));
        edit.Wire(projection, twiceNear, "a", "w");
        var distance = edit.Add("Max", "Distance (at least 2 cm)", ("b", "float", 0.02));
        edit.Wire(twiceNear, distance, "a");
        var ahead = edit.Add("ScalarToVector3", "Distance vector");
        edit.Wire(distance, ahead, "a", "value");
        var forward = edit.Add("MultiplyVector3", "Forward × distance");
        edit.Wire(edit.Axes, forward, "a", "zAxis");
        edit.Wire(ahead, forward, "b");
        var position = edit.Add("AddVector3", "In front of the camera");
        edit.Wire(edit.Axes, position, "a", "translation");
        edit.Wire(forward, position, "b");
        edit.Feed(position, "position");
        var perspective = edit.Add("Multiply", "200 × distance", ("b", "float", 200d));
        edit.Wire(distance, perspective, "a", "value");
        var heightAspect = edit.Add("Multiply", "Height × aspect");
        edit.Wire(projection, heightAspect, "a", "y");
        edit.Wire(projection, heightAspect, "b", "z");
        var orthographic = edit.Add("Multiply", "Orthographic cover", ("b", "float", 2d));
        edit.Wire(heightAspect, orthographic, "a");
        var cover = edit.Add("Max", "Cover the view");
        edit.Wire(perspective, cover, "a");
        edit.Wire(orthographic, cover, "b");
        var size = edit.Add("ScalarToVector2", "Quad size");
        edit.Wire(cover, size, "a", "value");
        edit.Feed(size, "size");
        return edit.Graph;
    }

    // The Direct Draw's position (its Draw Matrix) plus a 2 m circle in X-Z, 1 m up, one turn every 4.2 s; size 1.2 m.
    private static GraphSnapshot OrbitingQuad(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        var time = edit.Add("Time", "Time");
        var angle = edit.Add("Multiply", "Angle (1.5 rad/s)", ("b", "float", 1.5));
        edit.Wire(time, angle, "a");
        var cos = edit.Add("Cos", "Cos");
        edit.Wire(angle, cos, "a");
        var sin = edit.Add("Sin", "Sin");
        edit.Wire(angle, sin, "a");
        var x = edit.Add("Multiply", "X (radius 2 m)", ("b", "float", 2d));
        edit.Wire(cos, x, "a", "value");
        var z = edit.Add("Multiply", "Z (radius 2 m)", ("b", "float", 2d));
        edit.Wire(sin, z, "a", "value");
        var offset4 = edit.Add("ComposeVector4", "Orbit offset", ("g", "float", 1d), ("a", "float", 0d));
        edit.Wire(x, offset4, "r");
        edit.Wire(z, offset4, "b");
        var offset = edit.Add("Vector4ToVector3", "Orbit offset (XYZ)");
        edit.Wire(offset4, offset, "a", "value");
        var position = edit.Add("AddVector3", "Around the owner");
        edit.Wire(edit.Particle, position, "a", "position");
        edit.Wire(offset, position, "b");
        edit.Feed(position, "position");
        var size = edit.Add("FloatX2", "Quad size", ("value", "vector2", new double[] { 1.2, 1.2 }));
        edit.Feed(size, "size");
        return edit.Graph;
    }
}
