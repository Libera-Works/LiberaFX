using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    // #112 Post Process (docs/design/post-process.md): a continuous spark stream (rate only) and a hit on the screen every two seconds.
    // One pulse (1 at the hit, fading with exp(-12 t)) drives a warm flash, a radial blur towards the effect,
    // a little chromatic aberration and a vignette, all on one Post Process Screen at the top of the graph.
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
        var screen = root.Add(PostProcessLowering.KindName, "Hit on the screen",
            ("falloffStart", "float", 10d), ("falloffEnd", "float", 40d), ("screenFalloff", "bool", true));
        root.Wire(Scaled("Flash red", 3), screen, "flashR");
        root.Wire(Scaled("Flash green", 2), screen, "flashG");
        root.Wire(Scaled("Flash blue", 1), screen, "flashB");
        root.Wire(Scaled("Radial blur", 0.6), screen, "radialBlur");
        root.Wire(Scaled("Chromatic aberration", 0.01), screen, "aberration");
        root.Wire(Scaled("Vignette", 0.4), screen, "vignette");
        root.Comment("Hit Flash: every two seconds a pulse drives the Post Process Screen — a warm flash, a radial blur " +
            "towards the effect, chromatic aberration and a vignette. The Screen fades from 10 m to 40 m away and when the " +
            "effect leaves the view. Change the pulse curve or the scale nodes to retime the hit.");
        return root.Graph;
    }
}
