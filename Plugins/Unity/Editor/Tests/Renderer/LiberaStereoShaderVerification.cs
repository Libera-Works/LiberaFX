using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #220: XR that draws both eyes in one pass, as far as it can be checked without a headset. Every pass for a camera of the shaders
    /// of sprites, Procedural Materials, GPU models and Fluid 2D compiles for it, and its vertex program says the eye (it asks for a slice of
    /// the target). A buffer of draw arguments has the commands for two eyes behind those for one. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaStereoShaderVerification
    {
        static readonly string[] shaders = { "Libera/Sprite", "Libera/Procedural", "Libera/Procedural GPU Model", "Libera/GPU Model Unlit", "Libera/Fluid 2D" };

        public static void Run()
        {
            var failures = new List<string>();
            var compiled = 0;
            try
            {
                if (!LiberaFxEyes.Arguments(6, 100, 1, 2, 0, 9, 50, 3, 4, 0).SequenceEqual(new uint[] { 6, 100, 1, 2, 0, 9, 50, 3, 4, 0, 6, 200, 1, 2, 0, 9, 100, 3, 4, 0 }))
                    failures.Add("the draw arguments of two eyes");
                if (LiberaFxEyes.InOneDraw(null)) failures.Add("no camera has two eyes");
                foreach (var name in shaders)
                {
                    var shader = Shader.Find(name);
                    if (!shader) throw new InvalidOperationException("No shader " + name);
                    var data = ShaderUtil.GetShaderData(shader).ActiveSubshader;
                    for (var index = 0; index < data.PassCount; ++index)
                    {
                        var pass = data.GetPass(index);
                        if (pass.FindTagValue(new ShaderTagId("LightMode")).name == "ShadowCaster") continue;
                        var procedural = pass.HasShaderStage(UnityEditor.Rendering.ShaderType.Vertex) && name != "Libera/Procedural" && name != "Libera/Fluid 2D";
                        foreach (var extra in name == "Libera/Procedural" ? new[] { null, "LIBERA_RIBBON_VALUES", "LIBERA_RIBBON_STRIP" } : new string[] { null })
                        {
                            var keywords = new List<string> { "STEREO_INSTANCING_ON" };
                            if (procedural) keywords.Add("PROCEDURAL_INSTANCING_ON");
                            if (extra != null) keywords.Add(extra);
                            var what = name + ", pass " + index + ", " + string.Join(" ", keywords);
                            foreach (var stage in new[] { UnityEditor.Rendering.ShaderType.Vertex, UnityEditor.Rendering.ShaderType.Fragment })
                            {
                                var variant = pass.CompileVariant(stage, keywords.ToArray(), ShaderCompilerPlatform.D3D, BuildTarget.StandaloneWindows64);
                                ++compiled;
                                if (!variant.Success)
                                    failures.Add(what + ", " + stage + ": " + string.Join("; ", variant.Messages.Select(message => message.message)));
                                else if (stage == UnityEditor.Rendering.ShaderType.Vertex && !SaysTheSlice(variant.ShaderData))
                                    failures.Add(what + ": the vertex program does not say the eye");
                            }
                        }
                    }
                }
            }
            catch (Exception error) { failures.Add(error.ToString()); }
            if (failures.Count != 0) Debug.LogError("Stereo shaders FAILED:\n  " + string.Join("\n  ", failures));
            else Debug.Log("PASS: stereo shaders (" + compiled + " programs)");
            LiberaVerification.End(failures.Count == 0 ? 0 : 1);
        }

        // The name of the semantic stands in the program's output signature.
        static bool SaysTheSlice(byte[] program) =>
            System.Text.Encoding.ASCII.GetString(program).IndexOf("SV_RenderTargetArrayIndex", StringComparison.OrdinalIgnoreCase) >= 0;
    }
}
