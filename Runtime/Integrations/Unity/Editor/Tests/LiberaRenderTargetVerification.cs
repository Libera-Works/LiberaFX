using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Render targets (docs/design/post-process.md §1.2–§1.4, §2.1, #112 R3) in the built-in pipeline and in URP
    /// (LiberaFxPostProcessFeature on the renderer): sprites under a Render Texture target draw into their slot's
    /// per-camera texture, never into the scene, and the Distortion slot's consumer bends the image.
    /// Slot mechanics (LiberaRenderTargetVerification.Slots.cs): blends, per-renderer overrides and target.order within a
    /// slot, depth test, EveryFrame / InUse, unbinding, resolution scale, a game texture.
    /// Packages: CommentImageSmokeTests --render-target-fixtures DIR (framebuffer-default, cpu-, gpu- and
    /// direct-distortion.lfxp, the Distortion Ring material); LIBERAFX_RENDER_TARGET_FIXTURE_DIR=DIR. In front of black
    /// and white stripes, each distortion package must write the Distortion slot, leave the scene unchanged with the
    /// composite off, and bend the stripes with it on; the Framebuffer package draws into the scene.
    /// LIBERAFX_RENDER_TARGET_ARTIFACTS keeps the captures. Built-in runs in Play Mode, URP then in Edit Mode; Run exits the Editor itself (no -quit);
    /// a missing URP fails only with LIBERAFX_RENDER_TARGET_REQUIRE_URP=1.
    /// </summary>
    [InitializeOnLoad]
    public static partial class LiberaRenderTargetVerification
    {
        const string Key = "LiberaRenderTargetVerification.Active";
        const string UrpKey = "LiberaRenderTargetVerification.Urp";
        const int Size = 256;
        static readonly string[] Names = { "framebuffer-default", "cpu-distortion", "gpu-distortion", "direct-distortion", "direct-masked-distortion",
            "direct-model-distortion", "gpu-model-distortion", "direct-ribbon-distortion", "cpu-engine-distortion",
            "direct-metaball-distortion", "gpu-metaball-distortion" };
        static readonly List<string> failures = new List<string>();
        static readonly List<GameObject> stripes = new List<GameObject>();
        static LiberaFxSpawnableComponent effect;
        static Camera camera;
        static RenderTexture target;
        static string pipeline = "builtin";
        static Color32[] background;
        static int item, waits;
        static double deadline;
        static string report = "";

        static LiberaRenderTargetVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            try
            {
                Require(Path.IsPathRooted(Root), "Set LIBERAFX_RENDER_TARGET_FIXTURE_DIR to an absolute fixture folder.");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                GraphicsSettings.defaultRenderPipeline = null;
                QualitySettings.renderPipeline = null;
                if (Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_URP_ONLY") == "1") EditorApplication.delayCall += RunUrp;
                else EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error) { Finish(error); }
        }

        static string Root => Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_FIXTURE_DIR") ?? "";

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false)) return;
            if (state == PlayModeStateChange.EnteredEditMode && SessionState.GetBool(UrpKey, false))
            {
                SessionState.EraseBool(UrpKey);
                RunUrp();
                return;
            }
            if (state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureDeltaTime = 1f / 60;
                CreateCamera();
                deadline = EditorApplication.timeSinceStartup + 600;
                StartPipeline();
                EditorApplication.update += Tick;
            }
            catch (Exception error) { Finish(error); }
        }

        // URP runs in Edit Mode after the built-in pass, synchronously like LiberaDrawOrderVerification
        // (LIBERAFX_RENDER_TARGET_URP_ONLY=1 skips the built-in pass).
        static void RunUrp()
        {
            try
            {
                report = SessionState.GetString(UrpKey + ".Report", report);
                foreach (var failure in SessionState.GetString(UrpKey + ".Failures", "").Split('\n'))
                    if (failure.Length > 0 && !failures.Contains(failure)) failures.Add(failure);
                var urp = CreateUrp(out var note);
                if (urp == null)
                {
                    Require(Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_REQUIRE_URP") != "1", "URP is required: " + note);
                    Debug.LogWarning("LIBERA-SKIP {package:urp} the URP half did not run: " + note); // #280: the runner counts it as SKIP
                    Finish(null);
                    return;
                }
                GraphicsSettings.defaultRenderPipeline = urp;
                QualitySettings.renderPipeline = null;
                pipeline = "urp";
                CreateCamera();
                StartPipeline();
                while (true)
                {
                    CheckCurrent();
                    if (++item >= Names.Length) break;
                    Setup();
                }
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void CreateCamera()
        {
            camera = new GameObject("Render target camera").AddComponent<Camera>();
            camera.tag = "MainCamera";
            camera.orthographic = true;
            camera.orthographicSize = 8;
            camera.transform.position = new Vector3(0, 0, -20);
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.allowHDR = false;
            camera.allowMSAA = false;
            camera.enabled = false; // rendered on demand only
            target = new RenderTexture(Size, Size, 24);
            target.Create();
            camera.targetTexture = target;
        }

        // The slot checks, then the background without effects, then the first package.
        static void StartPipeline()
        {
            report += "-- " + pipeline + "\n";
            Check(LiberaFxRenderTargetSlots.Find("Distortion") is { Blend: LiberaFxRenderTargetBlend.Add, DepthTest: true } distortion &&
                distortion.Consumer == LiberaFxRenderTargetSlots.DistortionComposite && !distortion.KeepWhileInUse,
                "The shipped slots define Distortion (Add, depth test, distortion composite, EveryFrame).");
            SlotChecks(pipeline);
            MeshSlotChecks(pipeline);
            Stripes();
            // Every package runs in both pipelines. The first render of the Framebuffer package's default-material CPU
            // sprite can pause the batch editor for minutes while shader variants compile (URP used to skip it as a stall).
            item = 0;
            Setup();
        }

        static void Setup()
        {
            var name = Names[item];
            // As in the Unreal test: a view about 5 m across at the effect (in Unity the particles move down from the origin; the Direct
            // Draw sits at (1, 2, 3)), the background rendered without the effect first.
            var aim = name.StartsWith("direct", StringComparison.Ordinal) ? new Vector2(1, 2) : new Vector2(0, -1);
            camera.transform.position = new Vector3(aim.x, aim.y, -20);
            camera.orthographicSize = 2.5f;
            background = Render(pipeline + " " + name + "-background");
            var path = Path.Combine(Root, name + ".lfxp");
            Require(File.Exists(path), name + ".lfxp exists in " + Root);
            var bytes = File.ReadAllBytes(path);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            // The fixture's GPU Particle id is fresh per compile: read it from the package manifest.
            var program = Regex.Match(Encoding.UTF8.GetString(bytes), @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
            if (program.Success)
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 1, sizeScale = 1 } });
            MeshBindings(name, bindings);
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configure (" + effect.LastError + ")");
            owner.SetActive(true);
            // Camera-facing ribbons take Camera.main when they start, which skips disabled cameras.
            camera.enabled = true;
            try { Require(effect.Play() == NativeResult.Ok, name + ": plays (" + effect.LastError + ")"); }
            finally { camera.enabled = false; }
            Debug.Log("RENDERTARGET " + pipeline + " " + name + ": playing");
            // GPU particles emit one per second: advance past the first births.
            var elapsed = 0.0;
            for (var step = 0; step < 120; ++step)
            {
                elapsed += 1.0 / 60;
                Require(effect.AdvancePreview(elapsed) == NativeResult.Ok, name + ": advances (" + effect.LastError + ")");
            }
            waits = 3; // editor updates, not player frames: URP in batch mode may not advance Time.frameCount
            Debug.Log("RENDERTARGET " + pipeline + " " + name + ": advanced");
        }

        static void Tick()
        {
            try
            {
                Require(EditorApplication.timeSinceStartup < deadline, "Timeout");
                if (waits-- > 0) return;
                CheckCurrent();
                if (++item < Names.Length)
                {
                    Setup();
                    return;
                }
                // The built-in pass is done: URP continues in Edit Mode (RunUrp), keeping the results so far.
                EditorApplication.update -= Tick;
                SessionState.SetString(UrpKey + ".Report", report);
                SessionState.SetString(UrpKey + ".Failures", string.Join("\n", failures));
                SessionState.SetBool(UrpKey, true);
                EditorApplication.isPlaying = false;
            }
            catch (Exception error) { Finish(error); }
        }

        static void CheckCurrent()
        {
            var name = Names[item];
            Debug.Log("RENDERTARGET " + pipeline + " " + name + ": checking");
            Require(string.IsNullOrEmpty(effect.LastError), name + ": no playback error: " + effect.LastError);
            CheckPackage(name);
            effect.Stop();
            Object.DestroyImmediate(effect.gameObject);
            effect = null;
            if (item == Names.Length - 1)
            {
                foreach (var stripe in stripes) Object.DestroyImmediate(stripe);
                stripes.Clear();
            }
        }

        static void CheckPackage(string name)
        {
            var label = pipeline + " " + name;
            LiberaFxPostProcess.Enabled = false;
            Render(label + "-warmup");
            var off = Render(label + "-off");
            LiberaFxPostProcess.Enabled = true;
            var on = Render(label + "-on");
            var slot = LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Distortion");
            var written = 0;
            var blended = 0;
            if (slot)
                foreach (var texel in Read(slot, label + "-slot").GetPixels())
                    if (Mathf.Abs(texel.r) + Mathf.Abs(texel.g) > 1e-4f)
                    {
                        written++;
                        if (Mathf.Abs(texel.r - .2f) + Mathf.Abs(texel.g - .2f) > .002f) blended++;
                    }
            var drawnIntoScene = Differences(background, off);
            var bent = Differences(off, on);
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            var line = label + ": slot texels " + written + ", scene pixels changed without the composite " + drawnIntoScene +
                ", pixels bent by the composite " + bent + ", GPU runtimes " + gpu.Length;
            Debug.Log(line);
            report += line + "\n";
            if (name == "framebuffer-default")
            {
                Check(drawnIntoScene > 20 && written == 0, "The Framebuffer sprite draws into the scene, not a slot: " + line);
                return;
            }
            Check(written > 20, "The sprites write the Distortion slot: " + line);
            // #343: a masked material's pixels reach the slot whole (0.2, 0.2), whatever their opacity.
            Check(name != "direct-masked-distortion" || blended == 0, "Every texel has the material's colour (" + blended + " do not): " + line);
            // #285 stage 1: with compute, the CPU sprite under the target is built on the GPU sprite chain.
            if (name == "cpu-distortion")
                Debug.Log("RENDERTARGET " + label + ": GPU chain check " + (SystemInfo.supportsComputeShaders && LiberaFxCpuSpriteGpu.Enabled
                    ? "runs" : "skipped (compute " + SystemInfo.supportsComputeShaders + ", switch " + LiberaFxCpuSpriteGpu.Enabled + ")"));
            if (name == "cpu-distortion" && SystemInfo.supportsComputeShaders && LiberaFxCpuSpriteGpu.Enabled)
            {
                var onGpu = false;
                foreach (var spawnable in effect.GetComponentsInChildren<LiberaFxSpawnableComponent>())
                    foreach (var renderer in spawnable.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics ??
                                 (IReadOnlyList<LiberaFxCpuParticleRenderInstance>)Array.Empty<LiberaFxCpuParticleRenderInstance>())
                        onGpu |= renderer.DrawnOnGpu;
                Debug.Log("RENDERTARGET " + label + ": CPU sprite on the GPU sprite chain " + onGpu);
                Check(onGpu, "The CPU sprite under a Render Texture target draws through the GPU sprite chain: " + line);
            }
            Check(drawnIntoScene == 0, "Sprites under a Render Texture target never draw into the scene: " + line);
            Check(bent > 20, "The distortion composite bends the stripes behind the ring: " + line);
            Check(name != "gpu-distortion" || gpu.Length == 1, "The GPU particle runs: " + line);
        }

        // Black and white vertical stripes, a quarter unit wide (x -4..6), behind the effects (z = 10).
        static void Stripes()
        {
            var shader = Shader.Find(GraphicsSettings.currentRenderPipeline != null ? "Universal Render Pipeline/Unlit" : "Unlit/Color");
            Require(shader, "An unlit shader for the stripes.");
            for (var index = 0; index < 40; index += 2)
            {
                var stripe = GameObject.CreatePrimitive(PrimitiveType.Quad);
                Object.DestroyImmediate(stripe.GetComponent<Collider>());
                stripe.transform.position = new Vector3(-4 + index * .25f + .125f, 0, 10);
                stripe.transform.localScale = new Vector3(.25f, 16, 1);
                stripe.GetComponent<Renderer>().sharedMaterial = new Material(shader) { color = Color.white };
                stripes.Add(stripe);
            }
        }

        static int Differences(Color32[] a, Color32[] b)
        {
            var count = 0;
            for (var index = 0; index < a.Length; ++index)
                if (Math.Abs(a[index].r - b[index].r) + Math.Abs(a[index].g - b[index].g) + Math.Abs(a[index].b - b[index].b) > 6) count++;
            return count;
        }

        // One camera render into the 256 x 256 target (rows bottom first), kept as a PNG with LIBERAFX_RENDER_TARGET_ARTIFACTS.
        // URP renders through a standard render request (as LiberaDrawOrderVerification): Camera.Render with a playing
        // effect stalled the batch editor.
        static Color32[] Render(string name)
        {
            if (GraphicsSettings.currentRenderPipeline != null)
            {
                camera.targetTexture = null;
                var request = new RenderPipeline.StandardRequest { destination = target };
                Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                RenderPipeline.SubmitRenderRequest(camera, request);
                camera.targetTexture = target;
            }
            else camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            LiberaTestCapture.Save(image, "image");
            RenderTexture.active = previous;
            Save(image, name);
            var pixels = image.GetPixels32();
            Object.DestroyImmediate(image);
            return pixels;
        }

        // A float copy of a slot or game texture (rows bottom first).
        static Texture2D Read(RenderTexture texture, string name)
        {
            Require(texture, name + ": the texture exists");
            var copy = RenderTexture.GetTemporary(texture.width, texture.height, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            Graphics.Blit(texture, copy);
            var previous = RenderTexture.active;
            RenderTexture.active = copy;
            var image = new Texture2D(texture.width, texture.height, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, texture.width, texture.height), 0, 0);
            image.Apply();
            LiberaTestCapture.Save(image, "image");
            RenderTexture.active = previous;
            RenderTexture.ReleaseTemporary(copy);
            Save(image, name);
            return image;
        }

        static void Save(Texture2D image, string name)
        {
            var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_ARTIFACTS");
            if (string.IsNullOrEmpty(artifacts)) return;
            Directory.CreateDirectory(artifacts);
            File.WriteAllBytes(Path.Combine(artifacts, name + (image.format == TextureFormat.RGBAFloat ? ".exr" : ".png")),
                image.format == TextureFormat.RGBAFloat ? image.EncodeToEXR(Texture2D.EXRFlags.OutputAsFloat) : image.EncodeToPNG());
        }

        // URP through reflection (the Editor assembly does not reference URP): a renderer with LiberaFxPostProcessFeature.
        static RenderPipelineAsset CreateUrp(out string note)
        {
            note = "";
            var assetType = Type.GetType("UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset, Unity.RenderPipelines.Universal.Runtime");
            var dataBase = Type.GetType("UnityEngine.Rendering.Universal.ScriptableRendererData, Unity.RenderPipelines.Universal.Runtime");
            var featureType = Type.GetType("LiberaFx.Unity.Universal.LiberaFxPostProcessFeature, LiberaFx.Unity.Universal");
            if (assetType == null || dataBase == null) { note = "com.unity.render-pipelines.universal is not installed"; return null; }
            if (featureType == null) { note = "LiberaFx.Unity.Universal is not compiled"; return null; }
            var create = assetType.GetMethod("Create", BindingFlags.Public | BindingFlags.Static, null, new[] { dataBase }, null);
            if (create == null) { note = "UniversalRenderPipelineAsset.Create(ScriptableRendererData) not found"; return null; }
            // The default renderer (as LiberaDrawOrderVerification), then the feature added to it.
            var asset = (RenderPipelineAsset)create.Invoke(null, new object[] { null });
            var list = assetType.GetField("m_RendererDataList", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(asset) as Array;
            var data = list != null && list.Length > 0 ? list.GetValue(0) as ScriptableObject : null;
            if (data == null) { note = "the URP asset has no renderer data"; return null; }
            var feature = ScriptableObject.CreateInstance(featureType);
            feature.name = "LIBERA FX";
            ((IList)dataBase.GetProperty("rendererFeatures").GetValue(data)).Add(feature);
            (dataBase.GetField("m_RendererFeatureMap", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(data) as IList)?.Add(0L);
            dataBase.GetMethod("SetDirty", BindingFlags.Public | BindingFlags.Instance, null, Type.EmptyTypes, null)?.Invoke(data, null);
            foreach (var (name, value) in new (string, object)[] { ("msaaSampleCount", 1), ("supportsHDR", false), ("renderScale", 1f) })
            {
                try { assetType.GetProperty(name)?.SetValue(asset, value); }
                catch (Exception error) { note += name + ": " + error.GetBaseException().Message + "; "; }
            }
            return asset;
        }

        static void Set(object owner, string name, object value) =>
            owner.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(owner, value);

        static void Finish(Exception error)
        {
            EditorApplication.update -= Tick;
            SessionState.EraseBool(Key);
            SessionState.EraseBool(UrpKey);
            if (camera) Object.DestroyImmediate(camera.gameObject);
            LiberaFxPostProcess.Enabled = true;
            GraphicsSettings.defaultRenderPipeline = null;
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (error != null) Debug.LogError(report + "Render targets FAILED: " + error);
            else Debug.Log(report + "PASS: Unity draws sprites, models, ribbons, metaball materials and Engine Material sprites into render target slots (blend, order, depth, clear) and the distortion composite reads them, built-in and URP");
            EditorApplication.Exit(error == null ? 0 : 1);
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
