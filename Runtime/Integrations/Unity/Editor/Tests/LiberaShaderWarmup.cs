using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Debug = UnityEngine.Debug;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Test-harness step, not a verification: .agents/skills/liberafx-local-test-suites/scripts/run-unity-verifications.ps1
    /// runs it once per project before the verifications, with its own long time limit. A new project's Library has no
    /// compiled shader variants, and the Editor compiles them when a kernel is first dispatched or a pass first drawn, so
    /// without this step the first verification that touches the Fluid kernels or the sprite shader (minutes of FXC each)
    /// spends its own time limit compiling. This compiles every kernel of every package compute shader, on a clone and on
    /// the asset (one at a time: ComputeShader.IsSupported compiles a missing kernel synchronously; the runtime dispatches
    /// clones, whose kernels are compiled and cached apart from the asset's, #253), then compiles every pass of every package shader
    /// for each combination of its local keywords and each instancing mode (none, INSTANCING_ON, PROCEDURAL_INSTANCING_ON
    /// for the indirect and procedural draws), plus the default variant of the shaders the package finds by name,
    /// and exits cleanly. The passes compile synchronously at their request and count as done when it returns: in
    /// template-seeded projects ShaderUtil.IsPassCompiled never reported them (every seeded warm-up waited out the stall
    /// limit and ended at "2/40 shader passes", #253).
    /// Exit code 0 unless the step itself throws; compile errors stay the verifications' job to report.
    /// With URP installed it also makes the project's first URP activation happen here (#241): the URP visual checks switch
    /// to a URP asset, and the first switch in a project creates the URP global settings and runs the Material Upgrader,
    /// which re-imports about 70 assets. On Unity 7.0 that re-import during Play mode drops the bindings of the package's
    /// cloned compute shaders, so the GPU simulation stopped in the first URP check of a new project
    /// (LiberaGpuDecalVerification: the decal row never moved). Done here, it is over before any verification runs.
    /// </summary>
    public static class LiberaShaderWarmup
    {
        const string Tag = "LIBERA-WARMUP ";
        const int MaximumKeywordBits = 6;
        const double StallSeconds = 900;
        static readonly Regex KernelPragma = new Regex(@"^\s*#pragma\s+kernel\s+(\w+)", RegexOptions.Multiline);
        static readonly Regex ShaderFind = new Regex(@"Shader\.Find\(\s*""([^""]+)""\s*\)");
        static readonly string[] InstancingModes = { "", "INSTANCING_ON", "PROCEDURAL_INSTANCING_ON" };

        sealed class Request
        {
            public string Label;
            public Material Material;
            public int Pass;
            public bool Done;
        }

        static readonly List<Request> Pending = new List<Request>();
        static Stopwatch total, graphics;
        static int kernels, done;
        static double lastProgress;
        static StackTraceLogType stackTraces;
        static RenderPipelineAsset previousDefault, previousQuality;
        static bool urpActivated;

        public static void Run()
        {
            total = Stopwatch.StartNew();
            stackTraces = Application.GetStackTraceLogType(LogType.Log);
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            try
            {
                var root = PackageRoot();
                Debug.Log(Tag + "package root " + root + ", graphics " + SystemInfo.graphicsDeviceType);
                ActivateUrp();
                foreach (var path in AssetPaths("t:ComputeShader", root)) kernels += WarmCompute(path);
                Debug.Log(Tag + kernels + " compute kernels in " + Seconds(total));

                graphics = Stopwatch.StartNew();
                var shaders = new HashSet<Shader>();
                foreach (var path in AssetPaths("t:Shader", root))
                {
                    var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
                    if (shader && shaders.Add(shader)) RequestShader(shader, path, true);
                }
                // Shaders the package and its verifications look up by name (built-in ones such as Unlit/Color and Standard):
                // their default keywords only, since the package does not choose their keywords.
                foreach (var name in ShaderNames(root))
                {
                    var shader = Shader.Find(name);
                    if (shader && shaders.Add(shader)) RequestShader(shader, name, false);
                }
                Debug.Log(Tag + "requested " + Pending.Count + " shader passes in " + Seconds(graphics));
                lastProgress = graphics.Elapsed.TotalSeconds;
                EditorApplication.update += Poll;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Poll()
        {
            try
            {
                foreach (var request in Pending)
                {
                    if (request.Done || !ShaderUtil.IsPassCompiled(request.Material, request.Pass)) continue;
                    request.Done = true;
                    done++;
                    lastProgress = graphics.Elapsed.TotalSeconds;
                    Debug.Log(Tag + "pass " + request.Label + " at " + Seconds(graphics));
                }
                if (done == Pending.Count) { Finish(null); return; }
                if (graphics.Elapsed.TotalSeconds - lastProgress > StallSeconds)
                {
                    // Nothing finished for a long time: name what is left and stop (the verifications compile it if they need it).
                    foreach (var request in Pending.Where(r => !r.Done)) Debug.Log(Tag + "not compiled: " + request.Label);
                    Finish(null);
                }
            }
            catch (Exception error) { Finish(error); }
        }

        // #241: the first URP activation of the project (URP global settings, Material Upgrader re-import) happens now,
        // with the project's pipeline restored in Finish.
        static void ActivateUrp()
        {
            RenderPipelineAsset urp;
            string note;
            try { urp = LiberaVisualScene.CreateUrp(out note); }
            catch (Exception error) { urp = null; note = error.GetBaseException().Message; }
            if (urp == null) { Debug.Log(Tag + "no URP activation: " + note); return; }
            previousDefault = GraphicsSettings.defaultRenderPipeline;
            previousQuality = QualitySettings.renderPipeline;
            urpActivated = true;
            LiberaVisualScene.UsePipeline(urp);
            AssetDatabase.SaveAssets();
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            Debug.Log(Tag + "URP activated at " + Seconds(total));
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Poll;
            if (urpActivated)
            {
                // What the activation started (the Material Upgrader's re-import) finishes before the pipeline goes back.
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                GraphicsSettings.defaultRenderPipeline = previousDefault;
                QualitySettings.renderPipeline = previousQuality;
                AssetDatabase.SaveAssets();
                urpActivated = false;
            }
            foreach (var material in Pending.Select(r => r.Material).Distinct()) UnityEngine.Object.DestroyImmediate(material);
            if (error != null)
            {
                Debug.LogException(error);
                Debug.Log(Tag + "failed after " + Seconds(total));
            }
            else
            {
                Debug.Log(Tag + "done: " + kernels + " compute kernels, " + done + "/" + Pending.Count + " shader passes (" +
                    (graphics == null ? "0.0s" : Seconds(graphics)) + ") in " + Seconds(total));
            }
            Application.SetStackTraceLogType(LogType.Log, stackTraces);
            EditorApplication.Exit(error == null ? 0 : 1);
        }

        static string PackageRoot()
        {
            // This file lives in <package>/Editor/Tests; the package is wherever the project put it.
            foreach (var guid in AssetDatabase.FindAssets("LiberaShaderWarmup t:MonoScript"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (Path.GetFileName(path) != "LiberaShaderWarmup.cs") continue;
                return Path.GetDirectoryName(Path.GetDirectoryName(Path.GetDirectoryName(path))).Replace('\\', '/');
            }
            return "Assets";
        }

        static IEnumerable<string> AssetPaths(string filter, string root) =>
            AssetDatabase.FindAssets(filter, new[] { root }).Select(AssetDatabase.GUIDToAssetPath).Distinct().OrderBy(p => p, StringComparer.Ordinal);

        static IEnumerable<string> ShaderNames(string root)
        {
            var full = Path.GetFullPath(root);
            if (!Directory.Exists(full)) return Array.Empty<string>();
            return Directory.EnumerateFiles(full, "*.cs", SearchOption.AllDirectories)
                .SelectMany(file => ShaderFind.Matches(File.ReadAllText(file)).Cast<Match>().Select(m => m.Groups[1].Value))
                .Distinct().OrderBy(n => n, StringComparer.Ordinal).ToList();
        }

        static int WarmCompute(string path)
        {
            var source = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            if (!source) return 0;
            var names = KernelPragma.Matches(File.ReadAllText(path)).Cast<Match>().Select(m => m.Groups[1].Value).Distinct().ToList();
            var keywords = source.keywordSpace.keywords;
            var warmed = 0;
            // #253: a clone first, then the asset itself. The runtime dispatches clones (Object.Instantiate of the Resources
            // shader, "LiberaGpuParticle(Clone)"), and a clone does not use the kernels compiled for the imported asset: the
            // first clone in a project compiled Simulate again (427 s in a new copy) inside the first GPU verification. The
            // clone comes first because a clone made after the asset's kernels are loaded copies them in memory (0.0 s) and
            // leaves nothing in the shader cache for the next Editor process, as the runtime's clone is made from a fresh load.
            foreach (var clone in new[] { true, false })
            {
                foreach (var combination in Combinations(keywords.Length))
                {
                    var shader = keywords.Length == 0 && !clone ? source : UnityEngine.Object.Instantiate(source);
                    try
                    {
                        for (var i = 0; i < keywords.Length; i++) shader.SetKeyword(keywords[i], (combination & (1 << i)) != 0);
                        foreach (var name in names)
                        {
                            if (!shader.HasKernel(name)) { Debug.Log(Tag + "skip " + path + " " + name + " (not a kernel on this platform)"); continue; }
                            var watch = Stopwatch.StartNew();
                            var index = shader.FindKernel(name);
                            // IsSupported needs the compiled kernel, so it compiles the variant (synchronously) when it is missing.
                            var supported = shader.IsSupported(index);
                            shader.GetKernelThreadGroupSizes(index, out _, out _, out _);
                            Debug.Log(Tag + "compute " + path + " " + name + (clone ? " clone" : "") +
                                (keywords.Length == 0 ? "" : " keywords " + combination) + (supported ? "" : " (unsupported)") + " " + Seconds(watch));
                            warmed++;
                        }
                    }
                    finally { if (shader != source) UnityEngine.Object.DestroyImmediate(shader); }
                }
            }
            return warmed;
        }

        static void RequestShader(Shader shader, string label, bool keywordCombinations)
        {
            var space = shader.keywordSpace.keywords;
            // Only the shader's own local keywords (multi_compile_local / shader_feature_local), which the package sets per
            // material. The keyword space also lists global ones (XR stereo, pipeline keywords); every combination of those
            // is thousands of variants no verification draws (2026-12-14: over an hour on a new project).
            var keywords = keywordCombinations ? space.Where(k => !k.isOverridable).ToArray() : Array.Empty<LocalKeyword>();
            var modes = keywordCombinations ? InstancingModes : new[] { "" };
            var requested = 0;
            var watch = Stopwatch.StartNew();
            foreach (var mode in modes)
            {
                // Unity 7.0 throws on isValid of a default LocalKeyword, so test for the name first.
                var found = space.Where(k => k.name == mode).ToArray();
                if (mode.Length > 0 && found.Length == 0) continue;
                var instancing = found.FirstOrDefault();
                foreach (var combination in Combinations(keywords.Length))
                {
                    var material = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
                    for (var i = 0; i < keywords.Length; i++) material.SetKeyword(keywords[i], (combination & (1 << i)) != 0);
                    if (mode == "INSTANCING_ON") material.enableInstancing = true;
                    else if (mode.Length > 0) material.SetKeyword(instancing, true);
                    var name = label + " [" + string.Join(" ", material.enabledKeywords.Select(k => k.name).Concat(
                        material.enableInstancing ? new[] { "instanced" } : Array.Empty<string>())) + "]";
                    for (var pass = 0; pass < material.passCount; pass++)
                    {
                        // #253: synchronously, and done when CompilePass returns. In a project seeded from the template
                        // (#238) IsPassCompiled never reported the package's passes, asynchronous or not, although they
                        // were compiled (the changed Libera/Sprite took 29 s here, the others were in the template's cache):
                        // every seeded warm-up waited out the 15-minute stall limit and ended at "2/40 shader passes".
                        ShaderUtil.CompilePass(material, pass, true);
                        Pending.Add(new Request { Label = name + " pass " + pass, Material = material, Pass = pass, Done = true });
                        done++;
                        requested++;
                    }
                }
            }
            Debug.Log(Tag + "shader " + label + " (" + shader.name + ") " + requested + " passes" +
                (keywords.Length == 0 ? "" : " keywords " + string.Join(",", keywords.Select(k => k.name))) + " " + Seconds(watch));
        }

        // Every combination of up to MaximumKeywordBits keywords; with more, the default and each keyword alone.
        static IEnumerable<int> Combinations(int count)
        {
            if (count <= MaximumKeywordBits) return Enumerable.Range(0, 1 << count);
            return new[] { 0 }.Concat(Enumerable.Range(0, Math.Min(count, 30)).Select(i => 1 << i));
        }

        static string Seconds(Stopwatch watch) => watch.Elapsed.TotalSeconds.ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) + "s";
    }
}
