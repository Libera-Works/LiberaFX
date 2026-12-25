// Generated from Core/Shared/PostProcess/Modules.json by Tools/Write-PostProcessModules.py. DO NOT EDIT.
namespace LiberaFx.Unity
{
    /// <summary>One change of the screen that effects can ask for, and one material of the engine's post process.</summary>
    public enum LiberaFxPostProcessModule
    {
        None = 0,
        Distortion = 1,
        RadialBlur = 2,
        ChromaticAberration = 3,
        Negative = 4,
        Vignette = 5,
        Flash = 6,
    }

    internal static partial class LiberaFxPostProcessValues
    {
        internal const int Modules = 6;
        // What a material reads: Count numbers of the module's values from First on.
        internal static readonly Value[] Table =
        {
            new Value(LiberaFxPostProcessModule.RadialBlur, "_LiberaRadialBlurStrength", 0, 1),
            new Value(LiberaFxPostProcessModule.RadialBlur, "_LiberaRadialBlurCenter", 1, 2),
            new Value(LiberaFxPostProcessModule.ChromaticAberration, "_LiberaChromaticAberrationStrength", 0, 1),
            new Value(LiberaFxPostProcessModule.Negative, "_LiberaNegativeStrength", 0, 1),
            new Value(LiberaFxPostProcessModule.Vignette, "_LiberaVignetteStrength", 0, 1),
            new Value(LiberaFxPostProcessModule.Flash, "_LiberaFlashColor", 0, 3),
        };
    }
}
