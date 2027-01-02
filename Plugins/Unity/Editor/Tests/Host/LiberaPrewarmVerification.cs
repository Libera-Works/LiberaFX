using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #579 Prewarm, of each shipped sample:
    /// - it meets every kernel and every material of the CPU draws that one second of the sample uses, and every kernel that runs is in
    ///   Core's list of programs. What it misses is named and is a failure. (That every system and every Spawnable Group is shown, also
    ///   those that wait for a Signal, is Core's test RehearsalTests.)
    /// - no camera of the game draws it, and afterwards the scene, its picture and the random numbers are as before. What a running game
    ///   can notice is LiberaPrewarmSilenceVerification, in Play mode.
    /// - without a sun in the scene it shows once the shadows that an effect casts (#647), in both pipelines.
    /// The time that it saves is the driver's, which keeps what it compiled on the disk: no test in the Editor can show that.
    /// Env: LIBERAFX_UNITY_REFERENCE_FIXTURES (folder of samples), LIBERAFX_MATERIAL_PARAMETER_FIXTURES.
    /// Run LiberaFx.Unity.Editor.LiberaPrewarmVerification.Run (no -quit); it exits the Editor.
    /// </summary>
    public static class LiberaPrewarmVerification
    {
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "prewarm-verification.txt");
        static readonly List<string> problems = new List<string>(), errors = new List<string>();
        static readonly HashSet<string> drawn = new HashSet<string>(StringComparer.Ordinal);
        static string report = "", playing = "";
        static Camera game, view;
        static int pictures;
        const int Texels = 128; // of the picture that looks for a shadow, in each direction

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            Exception failure = null;
            var target = new RenderTexture(128, 72, 24);
            Application.logMessageReceived += Listen;
            Camera.onPreCull += Look;
            LiberaFxRenderSubmission.Issued = (submission, _, _, _) => drawn.Add(submission.material.shader.name + " " +
                string.Join(" ", submission.material.shaderKeywords.OrderBy(word => word, StringComparer.Ordinal)));
            try
            {
                game = new GameObject("Game camera").AddComponent<Camera>();
                game.enabled = false;
                game.targetTexture = target;
                game.transform.position = new Vector3(0, 1, -6);
                view = LiberaFxPrewarm.MakeView(game);
                var samples = Files("LIBERAFX_UNITY_REFERENCE_FIXTURES").ToArray();
                var played = samples.Count(Compare);
                report += played + " of " + samples.Length + " samples played\n";
                if (played < samples.Length * 3 / 4) problems.Add("Only " + played + " of " + samples.Length + " samples played.");
                Complete(samples.First(path => Path.GetFileName(path) == "GpuFireworks.lfxp"));
                foreach (var pipeline in new[] { null, LiberaVisualScene.SavedUrp() }.Distinct()) Shadows(pipeline);
            }
            catch (Exception error) { failure = error; }
            finally
            {
                Camera.onPreCull -= Look;
                Application.logMessageReceived -= Listen;
                LiberaFxRenderSubmission.Issued = null;
            }
            var good = failure == null && problems.Count == 0;
            File.WriteAllText(ResultPath, (good ? "PASS: Unity Prewarm\n" : "FAIL: " + failure + "\n" + string.Join("\n", problems) + "\n") + report);
            if (!good) Debug.LogError("Prewarm: " + failure + "\n" + string.Join("\n", problems));
            EditorApplication.delayCall += () => LiberaVerification.End(good ? 0 : 1);
        }

        static IEnumerable<string> Files(string variable)
        {
            var folders = Environment.GetEnvironmentVariable(variable);
            if (string.IsNullOrEmpty(folders)) throw new InvalidOperationException("Set " + variable + ".");
            return folders.Split(';').SelectMany(folder => Directory.GetFiles(folder, "*.lfxp")).OrderBy(path => path, StringComparer.Ordinal);
        }

        static void Listen(string text, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) errors.Add(text);
        }

        static LiberaFxEffectAsset Load(string path)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.name = Path.GetFileNameWithoutExtension(path);
            asset.SetPackageBytes(File.ReadAllBytes(path));
            return asset;
        }

        // What a script of the game could find while the hidden effect is there, asked from the one place that runs then: Unity's own camera event.
        static void Look(Camera camera)
        {
            if (playing == "") return;
            ++pictures;
            if (camera != view) problems.Add(playing + ": the camera " + camera.name + " draws while the effect is played.");
        }

        static (int objects, string random, string picture) World()
        {
            game.Render();
            var active = RenderTexture.active;
            RenderTexture.active = game.targetTexture;
            var pixels = new Texture2D(128, 72, TextureFormat.RGBA32, false);
            pixels.ReadPixels(new Rect(0, 0, 128, 72), 0, 0);
            RenderTexture.active = active;
            var picture = Hash128.Compute(pixels.GetRawTextureData<byte>().ToArray()).ToString();
            UnityEngine.Object.DestroyImmediate(pixels);
            return (Resources.FindObjectsOfTypeAll<Transform>().Count(item => item.gameObject.scene.IsValid()), JsonUtility.ToJson(LiberaFxRandom.State), picture);
        }

        // Plays it as Prewarm does. False when it cannot play here (it needs assets that only its project has).
        static bool Hidden(string path, out LiberaFxEffectAsset asset)
        {
            asset = Load(path);
            var before = World();
            var logged = errors.Count;
            playing = asset.name;
            pictures = 0;
            var like = Owner(asset);
            var problem = LiberaFxEffect.Rehearse(like, view);
            playing = "";
            UnityEngine.Object.DestroyImmediate(like.gameObject);
            errors.RemoveRange(logged, errors.Count - logged); // the other verifications judge what a sample says
            if (!before.Equals(World())) problems.Add(asset.name + ": the scene, the game's picture or its random numbers are others afterwards: " + before + ", " + World());
            if (problem == null && pictures == 0) problems.Add(asset.name + ": nothing was drawn.");
            return problem == null;
        }

        static bool Compare(string path)
        {
            drawn.Clear();
            var start = Dispatches();
            var played = Hidden(path, out var asset);
            var shown = new HashSet<string>(drawn, StringComparer.Ordinal);
            var warm = Ran(start);
            var effect = Owner(asset);
            var owner = effect.gameObject;
            effect.EffectCameraOverride = game;
            owner.SetActive(true);
            var logged = errors.Count;
            try
            {
                if (effect.Play() != NativeResult.Ok)
                {
                    if (played) problems.Add(asset.name + " does not play, but Prewarm says that it does.");
                    return false;
                }
                if (!played) { problems.Add(asset.name + " plays, but not in Prewarm."); return true; }
                drawn.Clear();
                start = Dispatches();
                for (var frame = 1; frame <= 30 && effect.AdvancePreview(frame / 30.0) == NativeResult.Ok; ++frame) game.Render();
                var ran = Ran(start);
                var list = LiberaFxEffect.KernelsOf(effect);
                foreach (var (module, kernel) in ran)
                {
                    var name = "kernel " + kernel + " of " + LiberaGpuModules.All[module].Name;
                    if ((list[module] >> kernel & 1) == 0) problems.Add(asset.name + " runs " + name + ", which Core's list of programs lacks.");
                    else if (!warm.Contains((module, kernel))) report += asset.name + ": " + name + " runs from the list only\n";
                }
                foreach (var missing in drawn.Where(item => !shown.Contains(item))) problems.Add(asset.name + " draws with " + missing + ", which Prewarm does not meet.");
                // A kernel that nobody runs costs the loading screen up to seconds.
                for (var module = 0; module < list.Length; ++module)
                {
                    if (list[module] == 0 || LiberaGpuModules.All[module] == null || warm.Concat(ran).Any(kernel => kernel.module == module)) continue;
                    var name = asset.name + ": Core's list names " + LiberaGpuModules.All[module].Name + ", which does not run";
                    if (LiberaGpuModules.All[module] == LiberaGpuModules.TopologySurface) problems.Add(name); else report += name + "\n";
                }
                report += asset.name + ": " + ran.Count + " kernels, " + drawn.Count + " of " + shown.Count + " materials\n";
                return true;
            }
            finally
            {
                errors.RemoveRange(logged, errors.Count - logged);
                UnityEngine.Object.DestroyImmediate(owner);
            }
        }

        static long[][] Dispatches() => Array.ConvertAll(LiberaGpuModules.All, module => (long[])module?.dispatches.Clone());

        static HashSet<(int module, int kernel)> Ran(long[][] start)
        {
            var result = new HashSet<(int, int)>();
            for (var module = 0; module < start.Length; ++module)
                for (var kernel = 0; kernel < (start[module]?.Length ?? 0); ++kernel)
                    if (LiberaGpuModules.All[module].dispatches[kernel] != start[module][kernel]) result.Add((module, kernel));
            return result;
        }

        static void Complete(string path)
        {
            var effect = Owner(Load(path));
            errors.Clear();
            LiberaFxKernelRunner.finished.Clear();
            var steps = new int[2];
            for (var run = 0; run < 2; ++run)
            {
                var prewarm = new LiberaFxPrewarm();
                for (var work = prewarm.Work(new[] { effect }, game); work.MoveNext();)
                {
                    ++steps[run];
                    if (prewarm.Done == 1) AsyncGPUReadback.WaitAllRequests();
                }
                if (!prewarm.IsDone || prewarm.Error != null || prewarm.Done != 1) problems.Add(path + ": Prewarm ended with " + prewarm.Error + ", " + prewarm.Done + " done");
            }
            report += effect.name + ": " + steps[0] + " steps, then " + steps[1] + "\n";
            if (steps[0] <= steps[1] + 1) problems.Add(path + ": a second Prewarm compiles again: " + steps[0] + " and " + steps[1] + " steps.");
            foreach (var error in errors) problems.Add(path + ": Prewarm wrote an error: " + error);
            UnityEngine.Object.DestroyImmediate(effect.gameObject);
        }

        // A wall 3 m behind the effect, in the last picture of its rehearsal: dark where the effect with Cast Shadows stands in the light. The
        // ball is 0.11 m in radius (a particle's 0.25 m at the Iso Level 0.5), so the picture is larger than Prewarm's own of 16 texels: here
        // one is 4 cm at the wall. In Built-in a white wall is brighter than 1 and a soft shadow as small as this fades away: there the wall is dark
        // and the shadow hard.
        static void Shadows(RenderPipelineAsset pipeline)
        {
            var before = GraphicsSettings.defaultRenderPipeline;
            var (distance, shadows) = (QualitySettings.shadowDistance, QualitySettings.shadows);
            LiberaVisualScene.UsePipeline(pipeline);
            QualitySettings.shadowDistance = 16; // over the picture alone
            QualitySettings.shadows = ShadowQuality.HardOnly;
            var suns = UnityEngine.Object.FindObjectsByType<Light>(FindObjectsSortMode.None).Where(light => light.enabled).ToArray();
            foreach (var sun in suns) sun.enabled = false;
            var eye = LiberaFxPrewarm.MakeView(game);
            var wall = GameObject.CreatePrimitive(PrimitiveType.Quad);
            var paint = new Material(wall.GetComponent<Renderer>().sharedMaterial);
            if (!pipeline) paint.color = new Color(.3f, .3f, .3f);
            wall.GetComponent<Renderer>().sharedMaterial = paint;
            try
            {
                wall.layer = LiberaFxPrewarm.Layer;
                wall.transform.SetPositionAndRotation(eye.transform.position + eye.transform.forward * 8, eye.transform.rotation);
                eye.fieldOfView = 36;
                var small = eye.targetTexture;
                eye.targetTexture = new RenderTexture(small) { width = Texels, height = Texels, hideFlags = HideFlags.DontSave };
                UnityEngine.Object.DestroyImmediate(small);
                wall.transform.localScale = Vector3.one * 40;
                foreach (var renderer in new[] { "direct-metaball", "cpu-metaball", "gpu-metaball" })
                {
                    var off = Picture(eye, "surface-" + renderer + "-opaque");
                    var on = Picture(eye, "shadow-" + renderer + "-opaque");
                    var ball = on.Count(color => color.g > .2f && color.g > color.r * 2); // the wall is grey
                    var deepest = off.Zip(on, (without, with) => without.r - with.r).Max();
                    var dark = off.Zip(on, (without, with) => without.r - with.r > .05f).Count(shade => shade);
                    var name = (pipeline ? "URP" : "Built-in") + ", a " + renderer;
                    report += name + ": " + ball + " texels, its shadow " + dark + ", at most " + deepest.ToString("F3") + " darker\n";
                    if (ball == 0) problems.Add(name + ": Prewarm does not draw it.");
                    if (dark == 0) problems.Add(name + ": Prewarm does not draw its shadow: the wall is at most " + deepest.ToString("F3") + " darker.");
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(wall);
                UnityEngine.Object.DestroyImmediate(paint);
                var target = eye.targetTexture;
                UnityEngine.Object.DestroyImmediate(eye.gameObject);
                UnityEngine.Object.DestroyImmediate(target);
                foreach (var sun in suns) sun.enabled = true;
                (QualitySettings.shadowDistance, QualitySettings.shadows) = (distance, shadows);
                LiberaVisualScene.UsePipeline(before);
            }
        }

        static Color[] Picture(Camera eye, string name)
        {
            var effect = Owner(Load(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_FIXTURES"), name + ".lfxp")));
            if (LiberaFxEffect.Rehearse(effect, eye) is { } problem) problems.Add(problem);
            UnityEngine.Object.DestroyImmediate(effect.gameObject);
            var flat = RenderTexture.GetTemporary(Texels, Texels, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            Graphics.Blit(eye.targetTexture, flat); // without its samples
            var active = RenderTexture.active;
            RenderTexture.active = flat;
            var pixels = new Texture2D(Texels, Texels, TextureFormat.RGBAFloat, false, true);
            pixels.ReadPixels(new Rect(0, 0, Texels, Texels), 0, 0);
            RenderTexture.active = active;
            RenderTexture.ReleaseTemporary(flat);
            var result = pixels.GetPixels();
            UnityEngine.Object.DestroyImmediate(pixels);
            return result;
        }

        static LiberaFxEffect Owner(LiberaFxEffectAsset asset)
        {
            var owner = new GameObject(asset.name);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            effect.ConfigureForSession(asset, null, true);
            return effect;
        }
    }
}
