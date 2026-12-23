using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #128 Rain and snow (docs/design/camera-views.md "Rain and snow"): three contrasting combinations of independent
// options. They are starting points, not the one way to make weather; the defaults are provisional.
//   CameraRainVolume  camera-relative wrap volume (Camera Wrap in the Render Graph), Camera bounds; no follow, and a
//                     jump needs no reaction (the wrap is always around the camera).
//   CameraSnowFollow  world-space emission around the camera (Camera Anchor, Position). Owner Discontinuity: a jump
//                     under 5 m keeps the flakes; a far jump kills them and prefills the new place (burst).
//   CameraDustAhead   world-space emission ahead of the camera (Camera Anchor, Position and yaw, 6 m ahead). Owner
//                     Discontinuity: any jump moves the motes with the emitter's change (Delta Matrix).
public static partial class ParticleSamples
{
    public const string CameraRainVolume = "CameraRainVolume";
    public const string CameraSnowFollow = "CameraSnowFollow";
    public const string CameraDustAhead = "CameraDustAhead";
    internal static readonly double[] RainBoxSize = [24, 14, 24];
    internal const double SnowFarJump = 5, SnowPrefill = 1200;

    // How a weather particle reacts to an Owner Discontinuity, all through ordinary nodes: a Float input of the
    // particle that zeroes Life or moves Position by the emitter's change (only particles older than this step), and
    // the Emission's external Burst.
    private enum Jump { None, Kill, Relocate }

    private sealed record WeatherPins(Guid Node, string? Jump, string? Burst);

    private static GraphSnapshot Weather(string name)
    {
        var root = new Builder();
        switch (name)
        {
            case CameraRainVolume:
            {
                // Simulated in a fixed 24 × 14 × 24 m box at the origin; drawn wrapped around the camera.
                WeatherParticle(root, "Rain", capacity: 6000, rate: 1500, initialBurst: 4000,
                    boxHalf: [12, 7, 12], emitter: null, velocity: [0.6, -11, 0], life: (2, 4), size: [0.015, 0.45],
                    color: [0.7, 0.8, 1, 0.55], render: RainRender);
                root.Comment("Camera Rain Volume · camera-relative wrap volume\n" +
                    "The rain falls in a fixed 24 × 14 × 24 m box; its Render Graph's Camera Wrap draws every drop around the " +
                    "camera (wrapped by the box size), so the volume is endless, never follows and needs no reaction to jumps. " +
                    "Edge Fade hides the faces; Facing (Velocity) stretches the drops along their fall. Bounds: Camera.\n" +
                    "カメラ相対の折り返しボリューム。シミュレーションは原点の箱のまま、描くときにカメラのまわりへ折り返します。");
                break;
            }
            case CameraSnowFollow:
            {
                var camera = root.Add("CurrentCamera", "Current Camera");
                var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position)",
                    ("offset", "vector3", new double[] { 0, 2, 0 }));
                root.Wire(camera, anchor, "camera", "matrix");
                var snow = WeatherParticle(root, "Snow", capacity: 4096, rate: 150, initialBurst: 1200,
                    boxHalf: [15, 6, 15], emitter: anchor, velocity: [0.2, -0.8, 0], life: (6, 12), size: [0.06, 0.06],
                    color: [1, 1, 1, 0.9], render: FadeByAge, jump: Jump.Kill, burst: SnowPrefill, look: SnowflakeMaterial);
                var jump = root.Add(OwnerDiscontinuityLowering.Kind, "Owner Discontinuity");
                var far = root.Add("Step", "Further than 5 m?", ("b", "float", SnowFarJump));
                root.Wire(jump, far, "a", "distance");
                var farJump = root.Add("Multiply", "Far jump this frame");
                root.Wire(jump, farJump, "a", "active");
                root.Wire(far, farJump, "b", "value");
                var signal = root.Add("Compare", "On a far jump", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5),
                    ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
                root.Wire(farJump, signal, "a");
                root.Wire(root.Add("Float", "Half", ("value", "float", 0.5)), signal, "b");
                root.Wire(farJump, snow.Node, snow.Jump!);
                root.Wire(signal, snow.Node, snow.Burst!, "event");
                root.Comment("Camera Snow Follow · world-space emission around the camera\n" +
                    "Camera Anchor (Follow: Position) keeps the 30 × 12 × 30 m emitter box around the camera; flakes stay in " +
                    "the world once born. Owner Discontinuity (a camera cut, a switch, a teleport): a jump under 5 m keeps the " +
                    "flakes; a far jump kills them (Update zeroes Life) and bursts 1,200 flakes at the new place. " +
                    "Camera Fade in the material fades flakes nearer than 2.5 m.\n" +
                    "ワールド空間でカメラのまわりに出します。5 m 未満の跳びはそのまま、遠くへの跳びでは消して新しい場所を先に埋めます。" +
                    "マテリアルの Camera Fade が、カメラから 2.5 m より近い雪を薄くします。");
                break;
            }
            default:
            {
                var camera = root.Add("CurrentCamera", "Current Camera");
                var anchor = root.Add(CameraFollowLowering.AnchorKind, "Follow the camera (position and yaw, 6 m ahead)",
                    ("rotation", "enum:b17b0000-0000-4000-8000-000000000e10", CameraFollowLowering.FollowYaw),
                    ("offset", "vector3", new double[] { 0, 0.5, 6 }));
                root.Wire(camera, anchor, "camera", "matrix");
                var dust = WeatherParticle(root, "Dust", capacity: 2048, rate: 120, initialBurst: 300,
                    boxHalf: [6, 1.5, 6], emitter: anchor, velocity: [1.5, 0.15, 0], life: (3, 5), size: [0.04, 0.04],
                    color: [0.9, 0.8, 0.6, 0.7], render: FadeByAge, jump: Jump.Relocate);
                var jump = root.Add(OwnerDiscontinuityLowering.Kind, "Owner Discontinuity");
                root.Wire(jump, dust.Node, dust.Jump!, "active");
                root.Comment("Camera Dust Ahead · world-space emission ahead of the camera\n" +
                    "Camera Anchor (Follow: Position and yaw, 6 m ahead) turns with where the camera looks but never tilts. " +
                    "On any Owner Discontinuity the existing motes move with the emitter's change (Update: Transform Point by " +
                    "the Emitter Delta Matrix), so the view keeps them.\n" +
                    "カメラの前方 6 m に出します（ヨーだけ追う）。持ち主が跳んだら、今あるパーティクルをエミッターの変化の分だけ置き直します。");
                break;
            }
        }
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The soft round flake of both snow samples. A flake that drifts past the lens would be a big bright ball: its alpha goes
    // from 0 at 0.5 m from the camera to its own at 2.5 m.
    private static readonly ProceduralRecipe SnowflakeMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Blend = "additive", OutputRegister = 3,
        Operations = [Pixel(30, 0, 0, [0]), Pixel(ProceduralResourceSchema.CameraFadeKind, 0, 0, [.5f, 2]), Pixel(29, 1, 2, [])]
    };

    // A CPU particle spawning uniformly in a box (moved by the emitter, if any) with a constant velocity, a random life
    // and an explicit Emission stage (rate + initial burst, plus an external Burst when burst is set), and its sprite
    // Render Graph edited by render. jump adds a "Jump" Float input used by Update.
    private static WeatherPins WeatherParticle(Builder root, string name, int capacity, double rate, double initialBurst,
        double[] boxHalf, Guid? emitter, double[] velocity, (double Min, double Max) life, double[] size, double[] color,
        Func<GraphSnapshot, GraphSnapshot> render, Jump jump = Jump.None, double? burst = null, ProceduralRecipe? look = null)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        spawn.Wire(spawn.Emit("Anywhere in the box", name + " box", "Box", boxHalf, follow: emitter is not null), output, "position", "position");
        spawn.Wire(spawn.Add("FloatX3", "Fall velocity", ("value", "vector3", velocity)), output, "velocity");
        var attributes = spawn.Add("CpuParticleAttributesInput", "Particle seed");
        var lifetime = spawn.Add("RandomFloat", "Random life", ("sampleIndex", "float", 7d), ("min", "float", life.Min), ("max", "float", life.Max));
        spawn.Wire(attributes, lifetime, "seed", "seed");
        spawn.Wire(lifetime, output, "life", "value");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", size)), output, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", color)), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Constant velocity", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(motion, updated, "velocity", "velocity");
        Guid? jumpInput = null;
        if (jump == Jump.None) update.Wire(motion, updated, "position", "position");
        else
        {
            // Gate = the Jump input × (Step Delta > 0): particles born this step (Step Delta 0) are left alone.
            jumpInput = update.Add("CpuParticleInputFloat", "Jump");
            var older = update.Add("Step", "Born before this step?", ("b", "float", 1e-9));
            update.Wire(input, older, "a", "stepDelta");
            var gate = update.Add("Multiply", "Jump gate");
            update.Wire(jumpInput.Value, gate, "a");
            update.Wire(older, gate, "b", "value");
            if (jump == Jump.Kill)
            {
                update.Wire(motion, updated, "position", "position");
                var killed = update.Add("Lerp", "Life → 0 on a jump", ("b", "float", 0d));
                update.Wire(input, killed, "a", "life");
                update.Wire(gate, killed, "c");
                update.Wire(killed, updated, "life", "value");
            }
            else
            {
                var emitterInput = update.Add("CpuParticleEmitterInput", "Emitter input");
                var moved = update.Add("TransformPoint", "Moved with the emitter");
                update.Wire(emitterInput, moved, "matrix", "deltaMatrix");
                update.Wire(motion, moved, "point", "position");
                var relocated = update.Add("LerpVector3", "Relocate on a jump");
                update.Wire(motion, relocated, "a", "position");
                update.Wire(moved, relocated, "b", "value");
                update.Wire(gate, relocated, "c");
                update.Wire(relocated, updated, "position", "value");
            }
        }

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, initialBurst, burst ?? 0, externalBurst: burst is not null);
        particle.AddChild("ParticleEmission", "Emission", emission.ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var spriteDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", render(RenderGraphSchema.CreateDefault(spriteDefinition.Kind)));
        if (render == RainRender)
        {
            // #128: the wrap draws around the camera, so the box is placed there (Camera bounds).
            particle.SetParameter(draw, RendererBounds.ModeParameterId, "string", RendererBounds.Camera);
            particle.SetParameter(draw, RendererBounds.ExtentParameterId, "vector3", RainBoxSize.Select(value => value / 2).ToArray());
            particle.SetParameter(draw, RendererBounds.PaddingParameterId, "float", 0.5);
        }
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", capacity));
        if (emitter is { } anchor) root.Wire(anchor, node, "emitterMatrix", "matrix");
        var texture = root.Add("ProceduralTexture", name + " texture");
        var procedural = look is null ? root.Add("ProceduralMaterial", name + " material", ("blend", "string", "additive"))
            : ProceduralNode(root, "ProceduralMaterial", name + " material", look);
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, node, CpuParticleSchema.PortId(material), "value");
        var burstSignal = emission.ChildGraph!.Nodes.FirstOrDefault(item => item.Kind.Value == "GroupInputSignal");
        return new WeatherPins(node, jumpInput is { } pin ? CpuParticleSchema.PortId(pin) : null,
            burstSignal is null ? null : ParticleEmission.PortId(burstSignal.Id));
    }

    // Opacity × a short fade in and out over the life: min(n, 1 - n) × 8, saturated.
    private static Guid AgeFade(RenderEdit edit)
    {
        var rest = edit.Add("Subtract", "1 - age", ("a", "float", 1d));
        edit.Wire(edit.Particle, rest, "b", "normalizedAge");
        var nearest = edit.Add("Min", "Nearer end of the life");
        edit.Wire(edit.Particle, nearest, "a", "normalizedAge");
        edit.Wire(rest, nearest, "b");
        var ramp = edit.Add("Multiply", "× 8", ("b", "float", 8d));
        edit.Wire(nearest, ramp, "a", "value");
        var fade = edit.Add("Saturate", "Age fade");
        edit.Wire(ramp, fade, "a");
        return fade;
    }

    // The particle colour with its alpha multiplied by opacity.
    private static void FeedAlpha(RenderEdit edit, Guid opacity, string? port = null)
    {
        var rgba = edit.Add("ColorToVector4", "Particle colour");
        edit.Wire(edit.Particle, rgba, "a", "color");
        var lanes = edit.Add("BreakVector4", "Colour lanes");
        edit.Wire(rgba, lanes, "a");
        var alpha = edit.Add("Multiply", "Alpha × fade");
        edit.Wire(lanes, alpha, "a", "w");
        edit.Wire(opacity, alpha, "b", port);
        var composed = edit.Add("ComposeVector4", "Faded colour");
        edit.Wire(lanes, composed, "r", "x");
        edit.Wire(lanes, composed, "g", "y");
        edit.Wire(lanes, composed, "b", "z");
        edit.Wire(alpha, composed, "a");
        var color = edit.Add("Vector4ToColor", "Colour");
        edit.Wire(composed, color, "a", "value");
        edit.Feed(color, "color");
    }

    private static GraphSnapshot FadeByAge(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        FeedAlpha(edit, AgeFade(edit), "value");
        return edit.Graph;
    }

    // Camera Wrap → Position (and Facing's position); Facing (Velocity) streaks; alpha × Edge Fade × age fade.
    private static GraphSnapshot RainRender(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        var wrap = edit.Add(RenderGraphCameraWrapLowering.Kind, "Camera Wrap (rain box)",
            ("size", "vector3", RainBoxSize), ("fade", "float", 2d));
        edit.Wire(edit.Particle, wrap, "position", "position");
        edit.Feed(wrap, "position", "position");
        var facing = edit.Find(RenderGraphOrientationLowering.FacingKind);
        edit.SetParameter(facing, "mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", RenderGraphOrientationLowering.Velocity);
        edit.Wire(wrap, facing, "position", "position");
        var opacity = edit.Add("Multiply", "Edge fade × age fade");
        edit.Wire(wrap, opacity, "a", "fade");
        edit.Wire(AgeFade(edit), opacity, "b", "value");
        FeedAlpha(edit, opacity);
        return edit.Graph;
    }
}
