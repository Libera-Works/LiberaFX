using System;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// CPU and GPU Metaball Renderer in Unity (docs/design/metaball-renderer.md), both with the built-in default
    /// lit vertex-colour material (Libera/Metaball).
    /// CPU: the package's CPU Metaball Renderer is created without throwing, Core's Marching Cubes mesher
    /// (libera_metaball_build) gives its surface mesh vertices (the render statistics count the uploaded
    /// vertices), and a camera render shows it.
    /// GPU: the Shader SDK gpu-metaball kernels and the Unity glue build the surface on the GPU; a diagnostic
    /// readback of DrawArgs shows a non-zero whole-triangle vertex count within the vertex budget, the runtime
    /// drew it (RenderMeshIndirect) and a camera render shows it.
    /// Fixtures: dotnet run --project Tests -- --metaball-fixture DIR (cpu-metaball.lfxp, gpu-metaball.lfxp);
    /// set LIBERAFX_METABALL_FIXTURE_DIR=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaMetaballVerification.Run in a dedicated project (no -quit); it exits the
    /// Editor and writes metaball-verification.txt beside Assets.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaMetaballVerification
    {
        const string Key = "LiberaMetaballVerification.Active";
        static LiberaFxEffect effect;
        static Camera camera;
        static int startFrame;
        static int phase, oneUploads;
        static string directory;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "metaball-verification.txt");

        static LiberaMetaballVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_METABALL_FIXTURE_DIR");
                Require(Path.IsPathRooted(directory ?? "") && File.Exists(Path.Combine(directory, "cpu-metaball.lfxp")) &&
                    File.Exists(Path.Combine(directory, "gpu-metaball.lfxp")), "Set LIBERAFX_METABALL_FIXTURE_DIR.");
                camera = new GameObject("Metaball camera").AddComponent<Camera>();
                Time.captureDeltaTime = 1f / 60f;
                camera.transform.position = new Vector3(0, 0, -3);
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                var light = new GameObject("Metaball light").AddComponent<Light>();
                light.type = LightType.Directional;
                light.transform.rotation = Quaternion.Euler(30, 20, 0);
                var shader = Shader.Find("Libera/Metaball");
                Require(shader != null && shader.isSupported, "The Libera/Metaball default shader is unavailable.");
                phase = 0;
                report = "";
                Start(Path.Combine(directory, "cpu-metaball.lfxp"), null);
            }
            catch (Exception error) { Finish(error); }
        }

        // Plays one fixture; gpuProgram: the GPU fixture's program node id (null for the CPU fixture).
        static void Start(string path, string gpuProgram)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            if (gpuProgram != null)
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = gpuProgram, spawnRate = 100, sizeScale = 1 } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject(gpuProgram == null ? "CPU metaball" : "GPU metaball");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            startFrame = Time.frameCount;
            EditorApplication.update += Check;
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || effect.EffectTime < 0.5) return;
            EditorApplication.update -= Check;
            try
            {
                Require(string.IsNullOrEmpty(effect.LastError), "No error: " + effect.LastError);
                if (phase != 1)
                {
                    var statistics = effect.RenderStatistics;
                    Require(statistics.activeSubmissions > 0, "The CPU metaball renderer has its submission.");
                    // #492: the balls of the first sample move and are meshed each frame; the Direct one rests and is meshed once.
                    if (phase == 0)
                    {
                        oneUploads = statistics.geometryUploads;
                        Require(statistics.geometryUploads > 1 && statistics.uploadedVertices > 0,
                            "The CPU metaball surface mesh has vertices (" + statistics.uploadedVertices + " vertices in " + statistics.geometryUploads + " uploads).");
                    }
                    else if (phase == 3)
                    {
                        // #499: two renderers with the same balls draw one mesh: as many uploads as the one renderer of phase 0, not twice.
                        Require(statistics.activeSubmissions == 2 && statistics.geometryUploads > 1 && statistics.geometryUploads * 2 < oneUploads * 3,
                            "Two renderers of one surface: " + statistics.activeSubmissions + " submissions, " + statistics.geometryUploads + " uploads, one renderer " + oneUploads + ".");
                    }
                    else
                        Require(statistics.geometryUploads == 1,
                            "A metaball at rest is uploaded once (" + statistics.geometryUploads + " uploads).");
                    var coverage = Coverage();
                    Require(coverage > 50, "The camera sees the CPU metaball surface (" + coverage + " pixels).");
                    report += (phase == 0 ? "cpu" : phase == 3 ? "shared" : "direct") + " uploadedVertices=" + statistics.uploadedVertices + " uploads=" + statistics.geometryUploads + " coverage=" + coverage + "\n";
                    effect.Stop();
                    Require(Coverage(true) < 10, "Stop clears the surface pixels.");
                    UnityEngine.Object.Destroy(effect.gameObject);
                    if (phase == 2)
                    {
                        phase = 3;
                        Start(Path.Combine(directory, "shared-metaball.lfxp"), null);
                        return;
                    }
                    if (phase == 3)
                    {
                        File.WriteAllText(ResultPath, report + "PASS: Unity draws CPU, GPU and Direct metaball surfaces; Stop clears each\n");
                        Finish(null);
                        return;
                    }
                    phase = 1;
                    var path = Path.Combine(directory, "gpu-metaball.lfxp");
                    // The fixture's GPU Particle id is fresh per compile: read it from the package manifest.
                    var program = System.Text.RegularExpressions.Regex.Match(System.Text.Encoding.UTF8.GetString(File.ReadAllBytes(path)),
                        @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
                    Require(program.Success, "The GPU metaball fixture has no GPU program.");
                    Start(path, program.Groups[1].Value);
                    return;
                }
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "One GPU runtime.");
                Require(gpu[0].MetaballMaterial != null && gpu[0].MetaballMaterial.shader == Shader.Find("Libera/Metaball"),
                    "The GPU metaball draws with the default Libera/Metaball material.");
                var args = gpu[0].ReadMetaballDrawArgsForDiagnostics(camera);
                Require(args[0] > 0 && args[0] % 3 == 0 && args[0] <= gpu[0].MetaballMaxVertices && args[1] == 1,
                    "DrawArgs has a whole-triangle vertex count within the budget (" + args[0] + " of " + gpu[0].MetaballMaxVertices + ").");
                var gpuCoverage = Coverage();
                Require(gpu[0].MetaballDrawCount > 0, "The GPU runtime drew the metaball surface.");
                Require(gpuCoverage > 50, "The camera sees the GPU metaball surface (" + gpuCoverage + " pixels).");
                report += "gpu vertices=" + args[0] + " draws=" + gpu[0].MetaballDrawCount + " coverage=" + gpuCoverage + "\n";
                effect.Stop();
                Require(Coverage(true) < 10, "Stop clears the GPU surface pixels.");
                UnityEngine.Object.Destroy(effect.gameObject);
                phase = 2;
                Start(Path.Combine(directory, "direct-metaball.lfxp"), null);
            }
            catch (Exception error) { Finish(error); }
        }

        // Pixels a camera render shows over the black background.
        static int Coverage(bool stopped = false)
        {
            var target = new RenderTexture(128, 128, 24);
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 128, 128), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                File.WriteAllBytes(Path.Combine(Directory.GetParent(Application.dataPath).FullName,
                    "metaball-" + phase + (stopped ? "-stopped" : "") + ".png"), pixels.EncodeToPNG());
                var count = 0;
                foreach (var pixel in pixels.GetPixels32())
                    if (pixel.r + pixel.g + pixel.b > 30) ++count;
                return count;
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(pixels);
                UnityEngine.Object.Destroy(target);
            }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, report + "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
