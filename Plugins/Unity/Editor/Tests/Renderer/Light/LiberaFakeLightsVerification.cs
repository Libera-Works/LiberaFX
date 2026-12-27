using System;
using System.Collections;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #150 the fake lights (lights-fake.lfxp, Tests/LightsFixture.cs), the same scene and numbers as Godot's fake_lights_smoke: five white
    /// particles 1 m apart along x, each a light of brightness 2 and radius 3 m, 1 m above a grey floor. Every 16th pixel of the floor is
    /// compared with the formula of docs/design/light-renderer.md (sections 3 and 7.2), for each size of the sum, without perspective from
    /// above and with it at a slant, also with the camera inside a light and with a near plane that cuts one, and with MSAA. A camera that
    /// sees no light (hidden effect, layer that it does not draw, looking away, no effect) records no pass. Then engine lights (lights.lfxp).
    /// Fixtures: LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES. Run LiberaFx.Unity.Editor.LiberaFakeLightsVerification.RunUrp or RunBuiltin (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFakeLightsVerification
    {
        const string Key = "LiberaFakeLightsVerification.Active", UrpKey = "LiberaFakeLightsVerification.Urp",
            MeasureKey = "LiberaFakeLightsVerification.Measure";
        const int Size = 512, PassesPerCamera = 4;
        // With several samples a pixel the last pass is two: one for the nearer surface of an edge, one for the farther.
        static int Passes(int samples) => 2 * (samples > 1 ? PassesPerCamera + 1 : PassesPerCamera);
        const float Floor = -1;
        static readonly Camera[] cameras = new Camera[2];
        static LiberaFxEffect effect;
        static IEnumerator steps;
        static int lastFrame = -1;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fake-lights-verification.txt");

        static LiberaFakeLightsVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void RunBuiltin() => Begin(false);

        public static void RunUrp() => Begin(true);

        // The cost on the card of the last pass with MSAA 4: one draw, as without MSAA, against the two that tell the surfaces of an edge
        // apart. Only under the measure lock.
        public static void MeasureUrp()
        {
            SessionState.SetBool(MeasureKey, true);
            Begin(true);
        }

        static void Begin(bool urp)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            if (!urp) LiberaVisualScene.UsePipeline(null);
            else if (LiberaVisualScene.CreateUrp(out var note) == null)
            {
                File.WriteAllText(ResultPath, "FAIL: " + note + "\n");
                LiberaVerification.End(1);
                return;
            }
            SessionState.SetBool(Key, true);
            SessionState.SetBool(UrpKey, urp);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                if (SessionState.GetBool(UrpKey, false))
                    LiberaVisualScene.UsePipeline(LiberaVisualScene.SavedUrp());
                Require(GraphicsSettings.currentRenderPipeline == SessionState.GetBool(UrpKey, false), "The pipeline of this run.");
                Scene();
                Hdr(true); // the light is brighter than 1 in places
                steps = SessionState.GetBool(MeasureKey, false) ? Measure() : Steps();
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Step()
        {
            if (Time.frameCount == lastFrame) return;
            lastFrame = Time.frameCount;
            try
            {
                if (!steps.MoveNext()) Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Scene()
        {
            RenderSettings.skybox = null;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(.45f, .40f, .35f);
            RenderSettings.reflectionIntensity = 0;
            var ground = GameObject.CreatePrimitive(PrimitiveType.Cube);
            ground.transform.position = new Vector3(0, Floor - .05f, 0);
            ground.transform.localScale = new Vector3(40, .1f, 40);
            var grey = new Material(Shader.Find(GraphicsSettings.currentRenderPipeline ? "Universal Render Pipeline/Lit" : "Standard")) { color = new Color(.7f, .7f, .7f) };
            grey.SetFloat(GraphicsSettings.currentRenderPipeline ? "_Smoothness" : "_Glossiness", 0);
            ground.GetComponent<Renderer>().sharedMaterial = grey;
            for (var index = 0; index < 2; ++index)
            {
                var camera = cameras[index] = new GameObject("Fake light camera " + index).AddComponent<Camera>();
                camera.enabled = false; // rendered by hand
                camera.aspect = 1; // also while it has no target
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.allowHDR = true;
                camera.nearClipPlane = .05f;
                camera.farClipPlane = 100;
                camera.fieldOfView = 75;
            }
            cameras[0].orthographic = true;
            cameras[0].orthographicSize = 5;
            cameras[0].transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
            cameras[1].transform.position = new Vector3(1, 3, 5);
            cameras[1].transform.LookAt(new Vector3(-1, Floor, 0));
        }

        static void Play(string file = "lights-fake.lfxp", bool byHand = false)
        {
            var variable = file.StartsWith("per-view") ? "LIBERAFX_DRAW_ORDER_FIXTURES" : file.StartsWith("fluid") ? "LIBERAFX_UNITY_WORLD_FIELD_FIXTURES" :
                "LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES";
            var directory = Environment.GetEnvironmentVariable(variable);
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply " + variable + ".");
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, file)));
            var owner = new GameObject("Lights");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>(), byHand) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
        }

        static object Wait() => null;

        static void Hdr(bool on)
        {
            foreach (var camera in cameras) camera.allowHDR = on;
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (pipeline) pipeline.GetType().GetProperty("supportsHDR").SetValue(pipeline, on);
        }

        // The pipeline takes the samples of the target only when it has MSAA itself.
        static void Msaa(int samples)
        {
            foreach (var camera in cameras) camera.allowMSAA = samples > 1;
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (pipeline) pipeline.GetType().GetProperty("msaaSampleCount").SetValue(pipeline, samples);
        }

        static IEnumerator Steps()
        {
            Require(LiberaFxQuality.FakeLightResolution == 0, "Automatic is the default.");
            var dark = Look("none", 1, 0);
            Play();
            for (var frame = 0; frame < 6; ++frame) yield return Wait();
            Require(effect.Statistics.MissingRenderers.Count == 0, "A Light Renderer of fake lights is not missing.");

            foreach (var (wanted, used) in new[] { (0.0, 1.0), (1.0, 1.0), (0.5, 0.5), (0.33, 1.0 / 3), (0.25, 0.25) })
            {
                LiberaFxQuality.FakeLightResolution = wanted;
                var seen = Look("size-" + Mathf.RoundToInt((float)wanted * 100), 1, 2 * PassesPerCamera);
                for (var index = 0; index < 2; ++index)
                {
                    if (wanted != 0) Require(Math.Abs(LiberaFxQuality.UsedFakeLightResolution(cameras[index]) - used) < .001, "Resolution " + wanted + " draws the sum at " +
                        LiberaFxQuality.UsedFakeLightResolution(cameras[index]) + ", expected " + used + ".");
                    Lit(seen[index], dark[index], cameras[index], "resolution " + wanted + ", camera " + index);
                }
                yield return Wait();
            }
            LiberaFxQuality.FakeLightResolution = -1;
            LiberaFxQuality.FakeLightResolution = double.NaN;
            LiberaFxQuality.FakeLightResolution = double.PositiveInfinity;
            Require(LiberaFxQuality.FakeLightResolution == .25, "A wrong resolution changes nothing.");
            LiberaFxQuality.FakeLightResolution = 0;

            // A camera without a light has no pass.
            effect.gameObject.SetActive(false);
            Same(Look("hidden", 1, 0)[0], dark[0], "a hidden effect");
            effect.gameObject.SetActive(true);
            effect.Play();
            for (var frame = 0; frame < 6; ++frame) yield return Wait();
            foreach (var camera in cameras) camera.cullingMask = ~(1 << 5);
            effect.gameObject.layer = 5;
            yield return Wait();
            yield return Wait();
            Same(Look("layer", 1, 0)[1], dark[1], "a layer that the camera does not draw");
            effect.gameObject.layer = 0;
            yield return Wait();
            yield return Wait();
            var before = cameras[1].transform.rotation;
            var place = cameras[1].transform.position;
            cameras[1].transform.SetPositionAndRotation(new Vector3(0, 0, 20), Quaternion.identity);
            Look("away", 1, PassesPerCamera);
            Require(LiberaFxQuality.UsedFakeLightResolution(cameras[1]) == 0, "A camera that looks away has no sum.");
            cameras[1].transform.SetPositionAndRotation(place, before);

            // The lights stand at x -3 to 1, y 0 and reach 3 m.
            foreach (var (name, from, near) in new[]
            {
                ("outside", new Vector3(-1, 2, 7), .05f), ("at the border of the middle light", new Vector3(-1, .5f, Mathf.Sqrt(8.75f)), .05f),
                ("inside", new Vector3(-1, .6f, 1.2f), .05f), ("in a light", new Vector3(-1, .3f, .1f), .05f),
                ("cut by the near plane", new Vector3(-1, 1, 3.5f), 1.5f), ("inside, cut by the near plane", new Vector3(-1, 1.5f, 1), 1.5f)
            })
            {
                cameras[1].nearClipPlane = near;
                cameras[1].transform.position = from;
                cameras[1].transform.LookAt(new Vector3(-.7f, Floor, -1));
                Bare(name);
                yield return Wait();
            }
            cameras[1].nearClipPlane = .05f;
            cameras[1].transform.SetPositionAndRotation(place, before);

            Msaa(4);
            dark = Dark(4);
            var smooth = Look("msaa", 4, Passes(4));
            for (var index = 0; index < 2; ++index) Lit(smooth[index], dark[index], cameras[index], "MSAA, camera " + index);
            foreach (var camera in cameras) camera.rect = new Rect(.5f, .25f, .5f, .5f);
            dark = Dark(4);
            smooth = Look("msaa-part", 4, Passes(4));
            for (var index = 0; index < 2; ++index) Lit(smooth[index], dark[index], cameras[index], "MSAA, a part of the target, camera " + index);
            Msaa(1);
            dark = Dark(1);
            var parts = Look("part", 1, 2 * PassesPerCamera);
            for (var index = 0; index < 2; ++index) Lit(parts[index], dark[index], cameras[index], "a part of the target, camera " + index);
            foreach (var camera in cameras) camera.rect = new Rect(0, 0, 1, 1);
            Split(1);
            Split(4);
            if (!GraphicsSettings.currentRenderPipeline)
            {
                foreach (var camera in cameras) camera.renderingPath = RenderingPath.DeferredShading; // the orthographic one stays forward
                dark = Dark(1);
                var deferred = Look("deferred", 1, 2 * PassesPerCamera);
                for (var index = 0; index < 2; ++index) Lit(deferred[index], dark[index], cameras[index], "deferred, camera " + index);
                foreach (var camera in cameras) camera.renderingPath = RenderingPath.Forward;
            }
            foreach (var step in Edges()) yield return step;

            // A dark floor in a picture of 8 bits a channel: the copy may not lose the colour that the light then makes strong.
            // At full resolution: a smaller sum is up to half a pixel beside its place, which hides an error of this size.
            Hdr(false);
            LiberaFxQuality.FakeLightResolution = 1;
            var ambient = RenderSettings.ambientLight;
            foreach (var part in new[] { .3f, .05f })
            {
                RenderSettings.ambientLight = ambient * part;
                yield return Wait();
                dark = Dark(1);
                var low = Look("8-bit-" + part, 1, 2 * PassesPerCamera);
                for (var index = 0; index < 2; ++index) Close(low[index], dark[index], cameras[index], "8 bits, " + part + " of the ambient light, camera " + index);
            }
            RenderSettings.ambientLight = ambient;
            LiberaFxQuality.FakeLightResolution = 0;
            Hdr(true);
            yield return Wait();

            dark = Dark(1);
            Object.Destroy(effect.gameObject);
            yield return Wait();
            yield return Wait();
            Same(Look("gone", 1, 0)[0], dark[0], "the effect is gone");
            foreach (var step in EngineLights(dark)) yield return step;
            foreach (var step in GpuLights(dark)) yield return step;
            foreach (var step in Allocations()) yield return step;
        }

        // #388: after its first frames an effect takes no managed memory, in its own step and in the cameras that draw it. The counts of
        // the cameras are compared with an empty scene, as the render pipeline has its own.
        static IEnumerable Allocations()
        {
            const int First = 30, Counted = 10;
            var target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear);
            foreach (var camera in cameras) camera.targetTexture = target;
            var tag = cameras[0].gameObject.AddComponent<LiberaFxRenderViews>(); // the other camera has no list
            tag.Views = new[] { "Game", "Extra" };
            Action render = () => { foreach (var camera in cameras) camera.Render(); };
            var time = 0.0;
            var result = NativeResult.Ok;
            Action advance = () => result = effect.AdvancePreview(time);
            var empty = 0;
            var wrong = "";
            foreach (var file in new[] { null, "per-view-gpu.lfxp", "lights-fake.lfxp", "lights.lfxp", "lights-gpu-fake.lfxp", "lights-gpu.lfxp", "per-view-gpu-decal.lfxp", "fluid-fields.lfxp" })
            {
                if (file != null) Play(file, true); // the last one: a Fluid 2D and a Fluid 3D that are read back for a Field
                time = 0;
                int stepped = 0, drawn = int.MaxValue;
                for (var frame = 0; frame < First + Counted; ++frame)
                {
                    time += 1.0 / 60;
                    var counts = frame >= First;
                    if (file != null)
                    {
                        if (counts) stepped += LiberaManagedAllocations.Count(advance);
                        else advance();
                        Require(result == NativeResult.Ok, file + ": " + result + ", " + effect.LastError);
                    }
                    if (counts) drawn = Math.Min(drawn, LiberaManagedAllocations.Count(render));
                    else render();
                    yield return Wait();
                }
                if (file == null)
                {
                    empty = drawn;
                    continue;
                }
                report += file + ": " + stepped + " allocations in " + Counted + " steps; a picture " + drawn + ", without an effect " + empty + "\n";
                if (stepped != 0 || drawn > empty)
                    wrong += file + ": " + stepped + " allocations in " + Counted + " steps, " + drawn + " in a picture, " + empty + " without an effect. ";
                Object.Destroy(effect.gameObject);
                yield return Wait();
                yield return Wait();
            }
            foreach (var camera in cameras) camera.targetTexture = null;
            target.Release();
            Object.Destroy(target);
            Object.Destroy(tag);
            Require(wrong == "", "Ordinary frames take memory. " + wrong);
        }

        // The same five lights from GPU particles (lights-gpu-fake.lfxp), alone and behind those of the CPU; then as engine lights.
        static IEnumerable GpuLights(Color[][] dark)
        {
            Play("lights-gpu-fake.lfxp");
            for (var frame = 0; frame < 6; ++frame) yield return Wait();
            Require(effect.Statistics.MissingRenderers.Count == 0, "GPU lights are not missing.");
            var runtime = effect.GetComponentInChildren<LiberaGpuParticleRuntime>();
            var seen = Look("gpu", 1, 2 * PassesPerCamera);
            for (var index = 0; index < 2; ++index) Lit(seen[index], dark[index], cameras[index], "GPU particles, camera " + index);

            // Its rows are evaluated once a step, by the first camera that sees its box; without one not at all, and there is no pass.
            var place = cameras[1].transform.position;
            var turn = cameras[1].transform.rotation;
            foreach (var camera in cameras) camera.transform.SetPositionAndRotation(new Vector3(0, 0, 60), Quaternion.identity);
            yield return Wait();
            var evaluations = runtime.LightEvaluations;
            Look("gpu-away", 1, 0);
            Require(runtime.LightEvaluations == evaluations, "Rows that no camera needs were evaluated.");
            cameras[0].transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
            cameras[1].transform.SetPositionAndRotation(place, turn);
            yield return Wait();
            evaluations = runtime.LightEvaluations;
            Look("gpu-back", 1, 2 * PassesPerCamera);
            Require(runtime.LightEvaluations == evaluations + 1, "Two cameras evaluated the rows " + (runtime.LightEvaluations - evaluations) + " times.");

            Msaa(4);
            var darkSmooth = Dark(4);
            var smooth = Look("gpu-msaa", 4, Passes(4));
            for (var index = 0; index < 2; ++index) Lit(smooth[index], darkSmooth[index], cameras[index], "GPU particles with MSAA, camera " + index);
            Msaa(1);

            var gpu = effect;
            Play("lights-fake.lfxp");
            effects = 2;
            for (var frame = 0; frame < 6; ++frame) yield return Wait();
            seen = Look("gpu-and-cpu", 1, 2 * PassesPerCamera);
            for (var index = 0; index < 2; ++index) Lit(seen[index], dark[index], cameras[index], "GPU and CPU particles, camera " + index);
            effects = 1;
            Object.Destroy(effect.gameObject);
            Object.Destroy(gpu.gameObject);
            yield return Wait();
            yield return Wait();
            Same(Look("gpu-gone", 1, 0)[0], dark[0], "the GPU lights are gone");

            var perObject = QualitySettings.pixelLightCount;
            QualitySettings.pixelLightCount = 8;
            foreach (var standIn in new[] { false, true })
            {
                var name = standIn ? "GPU stand-in" : "GPU engine lights";
                LiberaFxFakeLights.Refused = standIn;
                Play(standIn ? "lights-gpu-fake.lfxp" : "lights-gpu.lfxp");
                for (var frame = 0; frame < 6; ++frame) yield return Wait();
                runtime = effect.GetComponentInChildren<LiberaGpuParticleRuntime>();
                runtime.FlushLightsForVerification();
                Require(runtime.EngineLightObjects.Count == 3, name + ": " + runtime.EngineLightObjects.Count + " lights, expected 3.");
                seen = Look(name.Replace(' ', '-'), 1, 0);
                for (var index = 0; index < 2; ++index) Surface(seen[index], dark[index], cameras[index], name + ", camera " + index);
                effect.gameObject.SetActive(false);
                Same(Look("gpu-engine-hidden", 1, 0)[0], dark[0], name + ": a hidden effect");
                Object.Destroy(effect.gameObject);
                yield return Wait();
                yield return Wait();
                Require(Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None).Length == 0, name + ": no light is left.");
            }
            LiberaFxFakeLights.Refused = false;
            QualitySettings.pixelLightCount = perObject;
        }

        // lights.lfxp asks for engine lights, three at once: the particles with the lowest ids, at x = -3, -2 and -1. The same three where the
        // graphics card cannot draw fake lights.
        static IEnumerable EngineLights(Color[][] dark)
        {
            var perObject = QualitySettings.pixelLightCount;
            QualitySettings.pixelLightCount = 8;
            foreach (var standIn in new[] { false, true })
            {
                var name = standIn ? "stand-in" : "engine lights";
                LiberaFxFakeLights.Refused = standIn;
                Play(standIn ? "lights-fake.lfxp" : "lights.lfxp");
                for (var frame = 0; frame < 6; ++frame) yield return Wait();
                Require(effect.Statistics.MissingRenderers.Count == 0, name + ": not missing.");
                var lamps = Object.FindObjectsByType<Light>(FindObjectsSortMode.None);
                Array.Sort(lamps, (a, b) => a.transform.position.x.CompareTo(b.transform.position.x));
                Require(lamps.Length == 3, name + ": " + lamps.Length + " lights, expected 3.");
                for (var index = 0; index < 3; ++index)
                    Require(lamps[index].enabled && lamps[index].shadows == LightShadows.None && Vector3.Distance(lamps[index].transform.position, new Vector3(index - 3, 0, 0)) < .001f &&
                        Mathf.Abs(lamps[index].range - (GraphicsSettings.currentRenderPipeline ? 3 : 3 * LiberaFxEngineLights.BuiltinRange)) < .001f, name + ": light " + index + " at " + lamps[index].transform.position + ", range " + lamps[index].range);
                var seen = Look(name.Replace(' ', '-'), 1, 0);
                for (var index = 0; index < 2; ++index) Surface(seen[index], dark[index], cameras[index], name + ", camera " + index);
                effect.gameObject.SetActive(false);
                Same(Look("engine-hidden", 1, 0)[0], dark[0], name + ": a hidden effect");
                Object.Destroy(effect.gameObject);
                yield return Wait();
                yield return Wait();
                Require(Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None).Length == 0, name + ": no light is left.");
            }
            LiberaFxFakeLights.Refused = false;
            QualitySettings.pixelLightCount = perObject;
        }

        // The floor under three engine lights: its own colour times Core's falloff. URP has the same falloff. Built-in has its own
        // curve (LiberaFxEngineLights), and the report says how far the two are apart.
        static void Surface(Color[] seen, Color[] dark, Camera camera, string name)
        {
            var urp = (bool)GraphicsSettings.currentRenderPipeline;
            var albedo = Mathf.GammaToLinearSpace(.7f) * .96f; // the rest of a surface that is no metal is its shine
            float worst = 0, strongest = 0, most = 0, least = 10;
            var where = "";
            for (var y = 8; y < Size; y += 16)
                for (var x = 8; x < Size; x += 16)
                {
                    if (!OnFloor(camera, x, y, out var place)) continue;
                    float expected = 0, formula = 0;
                    for (var light = 0; light < 3; ++light)
                    {
                        var way = new Vector3(light - 3, 0, 0) - place;
                        var d = way.magnitude;
                        if (d < 3) formula += 2 * albedo * Mathf.Pow(1 - Mathf.Pow(d / 3, 4), 2) / (d * d) * way.y / d;
                        var part = d / (3 * LiberaFxEngineLights.BuiltinRange);
                        expected += 2 * albedo * LiberaFxEngineLights.BuiltinStrength / 9 / (1 + 25 * part * part) * Mathf.Clamp01((1 - part) * 5) * way.y / d;
                    }
                    if (urp) expected = formula;
                    var arrives = seen[y * Size + x].g - dark[y * Size + x].g;
                    strongest = Mathf.Max(strongest, expected);
                    if (formula > .2f)
                    {
                        most = Mathf.Max(most, arrives / formula);
                        least = Mathf.Min(least, arrives / formula);
                    }
                    var off = Mathf.Abs(arrives - expected) - (urp ? .06f : .15f) * expected; // Built-in: at a slant its rough surfaces shine more
                    if (off <= worst) continue;
                    worst = off;
                    where = x + ", " + y + ": " + arrives + ", expected " + expected;
                }
            report += name + ": brightest " + strongest.ToString("F3") + ", " + least.ToString("F3") + " to " + most.ToString("F3") + " of the formula where it is above 0.2, worst " + worst.ToString("F4") + "\n";
            Require(strongest > .4f, name + ": the light is bright enough to compare: " + strongest);
            Require(worst < .01f, name + ": the floor is " + worst + " off at " + where);
        }

        static IEnumerator Measure()
        {
            const int width = 1920, height = 1080, repeats = 400, rounds = 9;
            Play();
            for (var frame = 0; frame < 6; ++frame) yield return Wait();
            var camera = cameras[1];
            camera.aspect = (float)width / height;
            camera.transform.position = new Vector3(-1, .6f, 1.2f); // inside a light: it covers most of the picture
            camera.transform.LookAt(new Vector3(-.7f, Floor, -1));
            Msaa(4);
            yield return Wait();
            var target = new RenderTexture(width, height, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear) { antiAliasing = 4 };
            var image = new Texture2D(1, 1, TextureFormat.RGBAFloat, false, true);
            camera.targetTexture = target;
            // One picture whose last pass is drawn `times` times; reading a pixel waits for the card.
            double Picture(bool one, int times)
            {
                LiberaFxFakeLights.OneLastDraw = one;
                LiberaFxFakeLights.LastPassRepeats = times;
                var watch = System.Diagnostics.Stopwatch.StartNew();
                camera.Render();
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
                RenderTexture.active = null;
                return watch.Elapsed.TotalMilliseconds;
            }
            foreach (var one in new[] { true, false }) Picture(one, repeats); // the shaders are there
            var costs = new[] { new System.Collections.Generic.List<double>(), new System.Collections.Generic.List<double>() };
            for (var round = 0; round < rounds; ++round)
            {
                foreach (var one in round % 2 == 0 ? new[] { true, false } : new[] { false, true })
                    costs[one ? 0 : 1].Add((Picture(one, repeats) - Picture(one, 1)) / (repeats - 1));
                yield return Wait();
            }
            foreach (var cost in costs) cost.Sort();
            for (var index = 0; index < 2; ++index)
                report += "MSAA 4, " + width + " x " + height + ", " + SystemInfo.graphicsDeviceName + ", last pass as " + (index == 0 ? "one draw" : "two draws") +
                    ": median " + costs[index][rounds / 2].ToString("F4") + " ms, from " + costs[index][0].ToString("F4") + " to " + costs[index][rounds - 1].ToString("F4") + "\n";
            camera.targetTexture = null;
            Object.Destroy(target);
            Object.Destroy(image);
        }

        // A slanted bar about 8 pixels wide: lit before a dark wall, and dark before a lit wall. Along a row the light may only step
        // from the wall's colour to the bar's: a pixel that is brighter or darker than both its neighbours is a fringe.
        static IEnumerable Edges()
        {
            var ground = GameObject.Find("Cube").transform;
            var floor = ground.position;
            ground.position = new Vector3(0, -50, 0);
            var camera = cameras[1];
            var (place, turn, field) = (camera.transform.position, camera.transform.rotation, camera.fieldOfView);
            camera.transform.SetPositionAndRotation(new Vector3(-1, 0, 8), Quaternion.LookRotation(Vector3.back, Vector3.up));
            camera.fieldOfView = 40;
            var grey = ground.GetComponent<Renderer>().sharedMaterial;
            var bar = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var wall = GameObject.CreatePrimitive(PrimitiveType.Cube);
            foreach (var part in new[] { bar, wall })
            {
                part.layer = 6;
                part.GetComponent<Renderer>().sharedMaterial = new Material(grey);
            }
            var mask = camera.cullingMask;
            foreach (var (name, barZ, wallZ) in new[] { ("lit bar", -1f, -4f), ("dark bar", 4f, -1f) })
            {
                bar.transform.SetPositionAndRotation(new Vector3(-1, 0, barZ), Quaternion.Euler(0, 0, 7));
                bar.transform.localScale = new Vector3(.08f, 12, .08f);
                wall.transform.position = new Vector3(-1, 0, wallZ);
                wall.transform.localScale = new Vector3(30, 30, .1f);
                bar.GetComponent<Renderer>().sharedMaterial.color = Color.white * (barZ < 0 ? .8f : .3f);
                wall.GetComponent<Renderer>().sharedMaterial.color = Color.white * (barZ < 0 ? .3f : .8f);
                foreach (var samples in new[] { 1, 4 })
                {
                    Msaa(samples);
                    yield return Wait();
                    foreach (var each in cameras) each.cullingMask = 1 << 6;
                    var (without, smooth) = Fringes(Look("edge-dark", samples, 0)[1]);
                    foreach (var each in cameras) each.cullingMask = mask;
                    var (fringes, between) = Fringes(Look(name.Replace(' ', '-') + "-msaa" + samples, samples, Passes(samples))[1]);
                    report += name + ", MSAA " + samples + ": " + fringes + " fringe pixels (" + without + " without the light), " + between + " between the two colours (" + smooth + ")\n";
                    if (samples == 4) Require(smooth > 100, "The picture is multisampled: its edge without the light is smooth.");
                    Require(fringes == 0, name + ", MSAA " + samples + ": no pixel is brighter or darker than both neighbours.");
                    if (samples == 4) Require(between > .9f * smooth, name + ": the edge of what the light lights is as smooth as the picture.");
                }
            }
            Msaa(1);
            Object.Destroy(bar);
            Object.Destroy(wall);
            ground.position = floor;
            camera.transform.SetPositionAndRotation(place, turn);
            camera.fieldOfView = field;
            yield return Wait();
        }

        static (int fringes, int between) Fringes(Color[] seen)
        {
            int fringes = 0, between = 0;
            for (var y = 100; y < Size - 100; ++y)
                for (var x = 150; x < Size - 150; ++x)
                {
                    float left = seen[y * Size + x - 1].r, here = seen[y * Size + x].r, right = seen[y * Size + x + 1].r;
                    float low = Mathf.Min(left, right), high = Mathf.Max(left, right), least = .03f * high;
                    if (here > high + least || here < low - least) ++fringes;
                    else if (here > low + least && here < high - least) ++between;
                }
            return (fringes, between);
        }

        // Split screen: the two cameras side by side in one target, one after the other. Each half has its own light at its own place,
        // and the second camera leaves the first one's half as it was.
        static void Split(int samples)
        {
            Msaa(samples);
            var dark = Dark(samples);
            var target = RenderTexture.GetTemporary(2 * Size, Size, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear, samples);
            var image = new Texture2D(2 * Size, Size, TextureFormat.RGBAFloat, false, true);
            var before = LiberaFxFakeLights.RecordedPasses;
            Color[] first = null;
            for (var index = 0; index < 2; ++index)
            {
                cameras[index].rect = new Rect(.5f * index, 0, .5f, 1);
                cameras[index].targetTexture = target;
                cameras[index].Render();
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, 2 * Size, Size), 0, 0);
                image.Apply();
                RenderTexture.active = null;
                var name = "split screen, MSAA " + samples + ", camera " + index;
                Lit(image.GetPixels(index * Size, 0, Size, Size), dark[index], cameras[index], name);
                first ??= image.GetPixels(0, 0, Size, Size);
                Same(image.GetPixels(0, 0, Size, Size), first, name + ": the left half");
                cameras[index].targetTexture = null;
                cameras[index].rect = new Rect(0, 0, 1, 1);
            }
            LiberaTestCapture.Save(image, "fake-lights-split-" + samples);
            Require(LiberaFxFakeLights.RecordedPasses - before == Passes(samples), "split screen: passes of both cameras.");
            RenderTexture.ReleaseTemporary(target);
            Object.Destroy(image);
            Msaa(1);
        }

        // The slanting camera against the same picture without the light.
        static void Bare(string name)
        {
            var dark = Dark(1);
            Lit(Look(name.Replace(' ', '-').Replace(",", ""), 1, 2 * PassesPerCamera)[1], dark[1], cameras[1], "camera " + name);
        }

        static Color[][] Dark(int samples)
        {
            var mask = cameras[0].cullingMask;
            foreach (var camera in cameras) camera.cullingMask = 1 << 6; // the light is off by the layer of the effect, so the floor goes to layer 6
            var ground = GameObject.Find("Cube");
            ground.layer = 6;
            var dark = Look("dark", samples, 0);
            ground.layer = 0;
            foreach (var camera in cameras) camera.cullingMask = mask;
            return dark;
        }

        static Color[][] Look(string name, int samples, int passes)
        {
            var before = LiberaFxFakeLights.RecordedPasses;
            var pictures = new Color[2][];
            for (var index = 0; index < 2; ++index)
            {
                // Without HDR the camera's picture has the format of its target: 8 bits, sRGB.
                var hdr = cameras[index].allowHDR;
                // A camera with a part of the target: that part is again Size x Size.
                var side = cameras[index].rect.width < 1 ? 2 * Size : Size;
                var target = RenderTexture.GetTemporary(side, side, 24, hdr ? RenderTextureFormat.ARGBHalf : RenderTextureFormat.ARGB32,
                    hdr ? RenderTextureReadWrite.Linear : RenderTextureReadWrite.sRGB, samples);
                cameras[index].targetTexture = target;
                cameras[index].Render();
                RenderTexture.active = target;
                var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
                image.ReadPixels(cameras[index].pixelRect, 0, 0);
                image.Apply();
                var pixels = pictures[index] = image.GetPixels();
                for (var pixel = 0; pixel < pixels.Length && !hdr; ++pixel) pixels[pixel] = pixels[pixel].linear;
                LiberaTestCapture.Save(image, "fake-lights-" + name + "-" + index);
                RenderTexture.active = null;
                cameras[index].targetTexture = null;
                RenderTexture.ReleaseTemporary(target);
                Object.Destroy(image);
            }
            Require(LiberaFxFakeLights.RecordedPasses - before == passes, name + ": " + (LiberaFxFakeLights.RecordedPasses - before) + " passes, expected " + passes + ".");
            return pictures;
        }

        // Every 16th pixel that shows the floor, against the formula.
        static void Lit(Color[] seen, Color[] dark, Camera camera, string name)
        {
            float worst = 0, strongest = 0;
            var where = "";
            for (var y = 8; y < Size; y += 16)
                for (var x = 8; x < Size; x += 16)
                {
                    if (!OnFloor(camera, x, y, out var place)) continue;
                    Color before = dark[y * Size + x], after = seen[y * Size + x];
                    var weight = Weight(before, place);
                    for (var channel = 0; channel < 3; ++channel)
                    {
                        var expected = before[channel] + (before[channel] + .004f) * weight;
                        strongest = Mathf.Max(strongest, expected);
                        var off = Mathf.Abs(after[channel] - expected) - .02f * expected;
                        if (off <= worst) continue;
                        worst = off;
                        where = x + ", " + y + ": " + after + ", expected " + expected + " in channel " + channel + ", before " + before;
                    }
                }
            report += name + ": brightest " + strongest.ToString("F3") + ", worst " + worst.ToString("F4") + "\n";
            Require(strongest > .4f, name + ": the light is bright enough to compare: " + strongest);
            Require(worst < .01f, name + ": the floor is " + worst + " off at " + where);
        }

        // The same for every pixel, in shares of the colour, so that also the dark places far from the lights and at the end of their
        // reach count: at most half a step of the 8 bits (sRGB) and 3 % off.
        static void Close(Color[] seen, Color[] dark, Camera camera, string name)
        {
            float worst = 0;
            var where = "";
            for (var y = 0; y < Size; ++y)
                for (var x = 0; x < Size; ++x)
                {
                    if (!OnFloor(camera, x, y, out var place)) continue;
                    Color before = dark[y * Size + x], after = seen[y * Size + x];
                    var weight = Weight(before, place);
                    for (var channel = 0; channel < 3; ++channel)
                    {
                        var expected = Mathf.Clamp01(before[channel] + (before[channel] + .004f) * weight);
                        var off = Mathf.Abs(Mathf.LinearToGammaSpace(after[channel]) - Mathf.LinearToGammaSpace(expected)) - .5f / 255 -
                            (Mathf.LinearToGammaSpace(expected) - Mathf.LinearToGammaSpace(expected * .97f));
                        if (off <= worst) continue;
                        worst = off;
                        where = x + ", " + y + ": " + after + ", expected " + expected + " in channel " + channel + ", before " + before;
                    }
                }
            report += name + ": worst " + (worst * 255).ToString("F2") + " steps of 255\n";
            Require(worst < .25f / 255, name + ": the floor is " + worst * 255 + " steps off at " + where);
        }

        static bool OnFloor(Camera camera, int x, int y, out Vector3 place)
        {
            var ray = camera.ViewportPointToRay(new Vector3((x + .5f) / Size, (y + .5f) / Size, 0));
            place = Vector3.zero;
            if (ray.direction.y > -.05f) return false;
            place = ray.origin + ray.direction * ((Floor - ray.origin.y) / ray.direction.y);
            return Mathf.Abs(place.x) <= 19 && Mathf.Abs(place.z) <= 19;
        }

        static int effects = 1; // that shine at the same places

        // How strongly the lights raise the colour that is there.
        static float Weight(Color before, Vector3 place)
        {
            var arrives = 0f;
            for (var light = 0; light < 5; ++light) arrives += 2 * LightAt(new Vector3(light - 3, 0, 0), place);
            var top = Mathf.Max(before.r, before.g, before.b);
            return .4f / (top + .004f) * (.2f + .8f * top / (top + .006f)) * arrives * effects;
        }

        // Core's falloff and the wrap of a quarter, for the floor.
        static float LightAt(Vector3 light, Vector3 place)
        {
            var way = light - place;
            var d = way.magnitude;
            if (d >= 3) return 0;
            var edge = 1 - Mathf.Pow(d / 3, 4);
            var near = Mathf.Max(d, .2f);
            return edge * edge / (near * near) * Mathf.Clamp01((way.y / d + .25f) / 1.25f);
        }

        static void Same(Color[] seen, Color[] expected, string name)
        {
            var most = 0f;
            for (var index = 0; index < seen.Length; index += 7) most = Mathf.Max(most, Mathf.Abs(seen[index].grayscale - expected[index].grayscale));
            Require(most < .005f, name + ": the largest difference is " + most + ".");
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.EraseBool(Key);
            SessionState.EraseBool(UrpKey);
            SessionState.EraseBool(MeasureKey);
            LiberaFxFakeLights.LastPassRepeats = 1;
            LiberaFxFakeLights.OneLastDraw = false;
            LiberaFxFakeLights.Refused = false;
            Time.captureFramerate = 0;
            LiberaFxQuality.FakeLightResolution = 0;
            File.WriteAllText(ResultPath, report + (error == null ? "PASS: fake lights light the floor as the formula says\n" : "FAIL: " + error + "\n"));
            if (error != null) Debug.LogException(error);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
