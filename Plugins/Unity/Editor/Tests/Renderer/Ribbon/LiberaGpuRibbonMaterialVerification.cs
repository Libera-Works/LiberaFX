using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #181: a GPU Ribbon Renderer takes its look through the Material pin on the GPU Particle. With an Engine Material
    /// (Unlit/Color red, bound to /Game/LiberaTests/M_RibbonSurface) the strips the GPU builds are expanded
    /// into a surface drawn with it; with a Procedural Material the same surface runs its program (#341). A camera render of
    /// each must show it (red for the Engine Material). Same contract as Unreal's Libera.Editor.GpuRibbonMaterial and
    /// Godot's gpu_ribbon_material_smoke.gd.
    /// #378: then ribbon-width-*.lfxp, a white ribbon of Size 0.4 along +Y each, are measured in a flat picture: the GPU strip and
    /// its surfaces are 0.4 m wide, as the CPU ribbon is. #517: attributes-cpu takes its width and its white from custom attributes of red, wider particles.
    /// Fixtures: dotnet run --project Tests -- --topology-fixtures DIR (gpu-ribbon-engine / gpu-ribbon-procedural and
    /// gpu-ribbon-material.txt); set LIBERAFX_UNITY_TOPOLOGY_FIXTURES=DIR.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuRibbonMaterialVerification
    {
        const string Key = "LiberaGpuRibbonMaterialVerification.Active";
        const string UrpKey = "LiberaGpuRibbonMaterialVerification.Urp";
        static RenderPipelineAsset project, quality;
        static string[][] lines;
        static string directory, report;
        static Material red;
        static LiberaFxEffect effect;
        static int current, startFrame;
        static float cpuWidth;
        static Camera camera;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-ribbon-material-verification.txt");

        static LiberaGpuRibbonMaterialVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);
        /// <summary>The same in URP.</summary>
        public static void RunUrp() => Start(true);

        static void Start(bool urp)
        {
            SessionState.SetBool(UrpKey, urp);
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TOPOLOGY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_TOPOLOGY_FIXTURES.");
                lines = File.ReadAllLines(Path.Combine(directory, "gpu-ribbon-material.txt")).Select(line => line.Split(' ')).ToArray();
                Require(lines.Length == 2, "Two GPU ribbon material fixtures (engine, procedural).");
                // The wired ribbons (#562) get wider with the time: Tests/Engines/ribbon_width.py measures them, at a fixed step.
                var widths = File.ReadAllLines(Path.Combine(directory, "gpu-ribbon-width.txt")).Select(line => line.Split(' '))
                    .Where(line => !line[0].StartsWith("ribbon-width-wired-", StringComparison.Ordinal)).ToArray();
                Require(widths.Length == 8 && widths[0][0] == "ribbon-width-cpu" && widths[4][0] == "ribbon-width-slant-cpu", "Eight ribbon width fixtures, the CPU ribbons first.");
                lines = lines.Concat(widths).ToArray();
                (project, quality) = (GraphicsSettings.defaultRenderPipeline, QualitySettings.renderPipeline);
                if (SessionState.GetBool(UrpKey, false))
                {
                    var urp = LiberaVisualScene.CreateUrp(out var note);
                    Require(urp, "URP: " + note);
                    LiberaVisualScene.UsePipeline(urp);
                }
                camera = new GameObject("GPU ribbon camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -4); // close: the strips are thin, and Unlit/Color culls back faces
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                var light = new GameObject("GPU ribbon light").AddComponent<Light>();
                light.type = LightType.Directional;
                light.transform.rotation = Quaternion.Euler(30, 20, 0);
                // Unlit and untouched by the strips' vertex colour (Libera/Metaball multiplies by it): the picture is red where the surface is.
                var shader = Shader.Find("Unlit/Color");
                Require(shader != null && shader.isSupported, "The Unlit/Color shader is unavailable.");
                red = new Material(shader) { color = Color.red };
                report = "";
                current = 0;
                Spawn();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // One effect at a time in the picture: the fixture `current` names.
        static void Spawn()
        {
            var name = lines[current][0];
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            Set(bindings, "gpuPrograms", name.EndsWith("cpu", StringComparison.Ordinal) ? Array.Empty<LiberaFxUnityGpuProgramBinding>()
                : new[] { new LiberaFxUnityGpuProgramBinding { nodeId = lines[current][1], spawnRate = 1, sizeScale = 1 } });
            Set(bindings, "renderAssets", Array.Empty<LiberaFxUnityRenderAssetBinding>());
            Set(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "/Game/LiberaTests/M_RibbonSurface",
                material = red, tintPropertyName = "_Color" } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, name + ".lfxp")));
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + name + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + name + ": " + effect.LastError);
            startFrame = Time.frameCount;
        }

        static bool Measures => lines[current][0].StartsWith("ribbon-width-", StringComparison.Ordinal);

        static void Check()
        {
            // The ribbons that are measured need particles above and below the line one metre up.
            if (Time.frameCount < startFrame + 30 || effect.EffectTime < (Measures ? 3 : 0.5)) return;
            try
            {
                var name = lines[current][0];
                Require(string.IsNullOrEmpty(effect.LastError), name + " has no error: " + effect.LastError);
                if (Measures)
                {
                    var width = Width();
                    report += $"{name}: {width:F3} m\n";
                    if (name.EndsWith("cpu", StringComparison.Ordinal)) cpuWidth = width;
                    var wanted = name.Contains("slant") ? .24f : .4f; // #494: a Width Direction that shows 0.6 of the width
                    Require(Math.Abs(width - wanted) < .04f && Math.Abs(width - cpuWidth) < .03f,
                        $"{name}: {width:F3} m wide, not {wanted:F2}; the CPU ribbon {cpuWidth:F3} m: " + report);
                    Next();
                    return;
                }
                var engine = name.EndsWith("engine", StringComparison.Ordinal);
                var topologies = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                    .SelectMany(gpu => Enumerable.Range(0, gpu.TopologyCount).Select(gpu.Topology)).ToArray();
                Require(topologies.Length == 1 && topologies[0].Surface != null,
                    name + $" draws its ribbon as a surface with its material ({topologies.Length} GPU topologies).");
                var (lit, redPixels) = Coverage();
                report += $"{name}: lit={lit} red={redPixels}\n";
                if (engine) Require(redPixels > 50, name + ": the Engine Material draws the ribbon surface: " + report);
                else Require(lit > 50, name + ": the Procedural Material's ribbon is visible: " + report);
                Next();
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static void Next()
        {
            UnityEngine.Object.DestroyImmediate(effect.gameObject);
            if (++current < lines.Length)
            {
                Spawn();
                return;
            }
            EditorApplication.update -= Check;
            Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
            File.WriteAllText(ResultPath, report + "PASS: Unity draws GPU ribbons with their Material pin, as wide as their Size\n");
            Finish(null);
        }

        // Metres of the picture's middle line, one metre above the origin, that are lit.
        static float Width()
        {
            const float metres = 4;
            var (place, target) = (camera.transform.position, new RenderTexture(512, 512, 24));
            var pixels = new Texture2D(512, 512, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.orthographic = true;
                camera.orthographicSize = metres / 2;
                camera.transform.position = new Vector3(0, 1, -4);
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 512, 512), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, lines[current][0]);
                var engine = lines[current][0].EndsWith("engine", StringComparison.Ordinal); // only the Engine Material is red
                return pixels.GetPixels32().Skip(256 * 512).Take(512).Count(pixel => (engine ? pixel.r : pixel.g) > 60) * metres / 512;
            }
            finally
            {
                camera.targetTexture = null;
                camera.orthographic = false;
                camera.transform.position = place;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(target);
                UnityEngine.Object.Destroy(pixels);
            }
        }

        static (int Lit, int Red) Coverage()
        {
            var target = new RenderTexture(512, 512, 24);
            var pixels = new Texture2D(512, 512, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 512, 512), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                int lit = 0, red = 0;
                foreach (var pixel in pixels.GetPixels32())
                {
                    if (pixel.r + pixel.g + pixel.b > 30) ++lit;
                    if (pixel.r > 60 && pixel.g < 30 && pixel.b < 30) ++red;
                }
                return (lit, red);
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(target);
                UnityEngine.Object.Destroy(pixels);
            }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (SessionState.GetBool(UrpKey, false))
            {
                GraphicsSettings.defaultRenderPipeline = project;
                QualitySettings.renderPipeline = quality;
                SessionState.EraseBool(UrpKey);
            }
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
