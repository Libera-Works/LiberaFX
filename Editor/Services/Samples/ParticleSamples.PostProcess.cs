using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    // #112 Post Process (docs/design/post-process.md): a continuous spark stream (rate only) and a hit on the screen every two seconds.
    // One pulse (1 at the hit, fading with exp(-12 t)) drives a warm flash, a radial blur around the effect,
    // a little chromatic aberration and a vignette: Output Properties that the engine's post process reads (#526).
    private static GraphSnapshot HitFlash()
    {
        var root = new Builder();
        root.System(false, 0, 160, 1.2, [1, 0.6, 0.2, 1], name: "Impact sparks");
        var time = root.Add("Time", "Time");
        var rate = root.Add("Multiply", "One hit every two seconds", ("b", "float", 0.5));
        root.Wire(time, rate, "a");
        var phase = root.Add("Fraction", "Time since the hit (0-1)");
        root.Wire(rate, phase, "a");
        var decay = root.Add("Multiply", "Fade speed", ("b", "float", -12d));
        root.Wire(phase, decay, "a", "value");
        var pulse = root.Add("Exp", "Hit pulse (1 → 0)");
        root.Wire(decay, pulse, "a");
        Guid Scaled(string label, double amount)
        {
            var node = root.Add("Multiply", label, ("b", "float", amount));
            root.Wire(pulse, node, "a", "value");
            return node;
        }
        Guid Asks(string label, string name)
        {
            var property = PostProcessModules.Find(name)!;
            return root.Add(GraphNodeKind.OutputProperty.Value, label,
                [.. PostProcessModules.Parameters(property).Select(item => (item.Id, item.Type, (object)item.Value))]);
        }
        var light = root.Add("ComposeVector4", "Flash (RGB, linear)", ("a", "float", 1d));
        root.Wire(Scaled("Flash red", 0.9), light, "r");
        root.Wire(Scaled("Flash green", 0.6), light, "g");
        root.Wire(Scaled("Flash blue", 0.3), light, "b");
        var tint = root.Add("Vector4ToColor", "Flash color");
        root.Wire(light, tint, "a", "value");
        root.Wire(tint, Asks("Flash", "PostProcess.Flash.Color"), "value");
        // #556: a hit of about four metres: the blur ends there, falls off quickly and leaves the effect itself sharp.
        void Always(string label, string name, double value) => root.Wire(root.Add("Float", label, ("value", "float", value)), Asks(name[(name.LastIndexOf('.') + 1)..], name), "value");
        root.Wire(Scaled("Radial blur", 1), Asks("Radial Blur", "PostProcess.RadialBlur.Strength"), "value");
        Always("Blur ends at 4 m", "PostProcess.RadialBlur.Reach", 4);
        Always("Weaker towards the end", "PostProcess.RadialBlur.Falloff", 1.5);
        Always("Smear a third of the way", "PostProcess.RadialBlur.Length", .35);
        Always("The middle stays sharp", "PostProcess.RadialBlur.InnerRadius", .15);
        root.Wire(Scaled("Chromatic aberration", 0.01), Asks("Chromatic Aberration", "PostProcess.ChromaticAberration.Strength"), "value");
        root.Wire(Scaled("Vignette", 0.4), Asks("Vignette", "PostProcess.Vignette.Strength"), "value");
        root.Wire(root.Add("Float", "Full strength up to 10 m", ("value", "float", 10d)), Asks("Falloff Start", "PostProcess.FalloffStart"), "value");
        root.Wire(root.Add("Float", "Gone at 40 m", ("value", "float", 40d)), Asks("Falloff End", "PostProcess.FalloffEnd"), "value");
        root.Wire(root.Add("Bool", "Gone when the effect is out of view", ("value", "bool", true)), Asks("Fade Off Screen", "PostProcess.FadeOffScreen"), "value");
        root.Comment("Hit Flash: every two seconds a pulse asks the engine's post process for a warm flash, a radial blur " +
            "of four metres around the effect with a sharp middle, chromatic aberration and a vignette. It fades from 10 m to 40 m away and when the " +
            "effect leaves the view. Change the pulse curve or the scale nodes to retime the hit. " +
            "The level needs a LIBERA Post Process Controller.");
        return root.Graph;
    }
}
