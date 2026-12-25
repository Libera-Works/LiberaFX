using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #526 (docs/design/post-process.md §8): the Controller and the shipped materials, Run in the built-in pipeline, RunUrp in URP.
    /// Two views (in URP side by side in one picture; Unity stretches an image effect of the built-in pipeline over the whole of a render texture)
    /// look at a wall of small squares. modules.lfxp gives all values.
    /// Checks: without a Controller nothing changes and the log says once what to place; with only one module on, the picture is the plain one
    /// with the module's formula worked out here on the CPU; Distortion moves the picture; each view has the centre of the blur in its own place;
    /// the order of two materials changes the picture; weights and the switch of the Controller work; the materials are added once.
    /// Fixtures: --post-process-fixtures DIR and --render-target-fixtures DIR2; LIBERAFX_POST_PROCESS_FIXTURE_DIR, LIBERAFX_RENDER_TARGET_FIXTURE_DIR.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPostProcessControllerVerification
    {
        const string Key = "LiberaPostProcessControllerVerification.Active";
        const string UrpKey = "LiberaPostProcessControllerVerification.Urp";
        const int Wide = 256, High = 128;
        static readonly Camera[] cameras = new Camera[2];
        static readonly LiberaFxPostProcessModule[] compared = { LiberaFxPostProcessModule.RadialBlur, LiberaFxPostProcessModule.ChromaticAberration,
            LiberaFxPostProcessModule.Negative, LiberaFxPostProcessModule.Vignette, LiberaFxPostProcessModule.Flash };
        static LiberaFxEffect modules, ring;
        static LiberaFxPostProcessController controller;
        static RenderPipelineAsset previousPipeline;
        static readonly RenderTexture[] targets = new RenderTexture[2]; // URP: the same one twice
        static int startFrame, warnings;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "post-process-controller-verification.txt");

        static LiberaPostProcessControllerVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);
        public static void RunUrp() => Start(true);
        static bool Urp => SessionState.GetBool(UrpKey, false);

        static void Start(bool urp)
        {
            SessionState.SetBool(UrpKey, urp);
            SessionState.SetBool(Key, true);
            File.WriteAllText(ResultPath, "STARTED\n");
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static string Fixture(string variable, string name)
        {
            var path = Path.Combine(Environment.GetEnvironmentVariable(variable) ?? "", name);
            Require(Path.IsPathRooted(path) && File.Exists(path), "Set " + variable + " (" + name + ").");
            return path;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                LiberaVisualScene.UsePipeline(null);
                if (Urp)
                {
                    var pipeline = LiberaVisualScene.CreateUrpWithPostProcess(out var note);
                    Require(pipeline != null, "URP: " + note);
                    LiberaVisualScene.UsePipeline(pipeline);
                }
                Time.captureDeltaTime = 1f / 60f;
                Application.logMessageReceived += Heard;
                for (var side = 0; side < 2; ++side)
                {
                    targets[side] = Urp && side == 1 ? targets[0] : new RenderTexture(Urp ? Wide : Wide / 2, High, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                    var camera = cameras[side] = new GameObject("view " + side).AddComponent<Camera>();
                    camera.transform.rotation = Quaternion.Euler(0, side * 20, 0);
                    camera.fieldOfView = 90;
                    camera.clearFlags = CameraClearFlags.SolidColor;
                    camera.backgroundColor = Color.gray;
                    camera.allowHDR = true;
                    camera.allowMSAA = false;
                    if (Urp) camera.rect = new Rect(side * .5f, 0, .5f, 1);
                    camera.targetTexture = targets[side];
                    camera.enabled = false;
                }
                // A wall of squares of different brightness, so that every shift shows.
                var random = new System.Random(526);
                var squares = new Texture2D(48, 48, TextureFormat.RGBA32, false) { filterMode = FilterMode.Bilinear };
                squares.SetPixels32(Enumerable.Range(0, 48 * 48).Select(_ => new Color32((byte)random.Next(200), (byte)random.Next(200), (byte)random.Next(200), 255)).ToArray());
                squares.Apply();
                var wall = GameObject.CreatePrimitive(PrimitiveType.Quad);
                wall.transform.position = new Vector3(0, 0, 7);
                wall.transform.localScale = new Vector3(30, 30, 1);
                wall.GetComponent<Renderer>().material = new Material(Shader.Find(Urp ? "Universal Render Pipeline/Unlit" : "Unlit/Texture")) { mainTexture = squares };

                modules = Play(Fixture("LIBERAFX_POST_PROCESS_FIXTURE_DIR", "modules.lfxp"));
                ring = Play(Fixture("LIBERAFX_RENDER_TARGET_FIXTURE_DIR", "direct-distortion.lfxp"), new Vector3(-1, -2, 0));
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Heard(string text, string stack, LogType type)
        {
            if (text.Contains("has no Controller for it")) ++warnings;
        }

        static LiberaFxEffect Play(string path, Vector3 at = default)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject(Path.GetFileNameWithoutExtension(path));
            owner.transform.position = at == default ? new Vector3(.6f, .4f, 3) : at;
            owner.SetActive(false);
            var player = owner.AddComponent<LiberaFxEffect>();
            player.SkipUnseenDraws = false;
            Require(player.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure: " + player.LastError);
            owner.SetActive(true);
            Require(player.Play() == NativeResult.Ok, "Play: " + player.LastError);
            return player;
        }

        static void Only(LiberaFxPostProcessModule module)
        {
            foreach (var item in LiberaFxPostProcessSetup.Modules) controller.SetModuleWeight(item, item == module ? 1 : 0);
        }

        // One effect is seen, the others lie on a layer that no camera draws: all of them stay at the same time.
        static void Show(LiberaFxEffect only)
        {
            foreach (var effect in new[] { modules, ring })
                foreach (var part in effect.GetComponentsInChildren<Transform>(true)) part.gameObject.layer = effect == only ? 0 : 31;
            foreach (var camera in cameras) camera.cullingMask = ~(1 << 31);
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 20) return;
            EditorApplication.update -= Check;
            try
            {
                foreach (var effect in new[] { modules, ring }) Require(string.IsNullOrEmpty(effect.LastError), effect.name + ": " + effect.LastError);
                Show(null);
                Render("warm");
                var plain = Render("plain");
                Show(modules);
                Require(Different(plain, Render("no-controller")) == 0, "Without a Controller no module changes the screen.");
                Require(warnings == 1, "The log says once what to place (" + warnings + ").");

                foreach (var item in LiberaFxPostProcessSetup.Incomplete()) LiberaFxPostProcessSetup.Add(item);
                Require(LiberaFxPostProcessSetup.Incomplete().Length == 0, "Every material is there.");
                if (!Urp) Require(cameras[0].GetComponents<LiberaFxScreenMaterial>().Length == 6 && cameras[0].GetComponents<LiberaFxScreenMaterial>().All(item => item.material), "Six materials on the camera.");
                controller = new GameObject("controller").AddComponent<LiberaFxPostProcessController>();
                Show(null);
                Require(Different(plain, Render("controller-alone")) == 0, "A Controller without an effect changes nothing.");
                Show(modules);
                foreach (var module in compared)
                {
                    Only(module);
                    var now = Render("new-" + module);
                    var expected = Expected(module, plain);
                    int changed = Different(plain, now), other = Different(expected, now);
                    report += module + ": changes " + changed + " pixels, differs from its formula in " + other + "\n";
                    Require(changed > 1000 && other <= 40, report);
                }

                // The values that each view got.
                Only(LiberaFxPostProcessModule.RadialBlur);
                Render("centre");
                var centres = new float[2][];
                for (var side = 0; side < 2; ++side)
                {
                    centres[side] = new float[3];
                    Require(controller.TryGetModuleValues(cameras[side], LiberaFxPostProcessModule.RadialBlur, centres[side]), "The view has a blur.");
                    var place = cameras[side].WorldToViewportPoint(modules.transform.position);
                    report += "view " + side + ": strength " + centres[side][0] + ", centre " + centres[side][1] + ", " + centres[side][2] + "\n";
                    Require(Mathf.Abs(centres[side][0] - .8f) < 1e-3f && Mathf.Abs(centres[side][1] - place.x) < 2e-3f && Mathf.Abs(centres[side][2] - (1 - place.y)) < 2e-3f, report);
                }
                Require(!controller.TryGetModuleValues(cameras[0], LiberaFxPostProcessModule.Flash, new float[3]), "A module that the game has turned off is off.");

                // The buffer, and what the game does with it.
                Show(ring);
                Only(LiberaFxPostProcessModule.Distortion);
                var newRing = Render("new-Distortion");
                report += "Distortion: changes " + Different(plain, newRing) + "\n";
                Require(Different(plain, newRing) > 100, report);
                controller.SetModuleWeight(LiberaFxPostProcessModule.Distortion, .5f);
                var half = Different(newRing, Render("half-Distortion"));
                Require(half > 20, "Half the weight is half the distortion (" + half + ").");

                // Everything, and the switches for everything.
                Show(modules);
                foreach (var item in LiberaFxPostProcessSetup.Modules) controller.SetModuleWeight(item, 1);
                var all = Render("all");
                Require(Different(plain, all) > 1000, "All modules together.");
                controller.Weight = 0;
                Require(Different(plain, Render("weight-0")) == 0, "Weight 0 is off.");
                controller.Weight = 1;
                if (!Urp)
                {
                    // The order of the components is the order on the screen.
                    foreach (var camera in cameras)
                    {
                        var own = camera.GetComponents<LiberaFxScreenMaterial>();
                        (own[0].module, own[5].module) = (own[5].module, own[0].module);
                        (own[0].material, own[5].material) = (own[5].material, own[0].material);
                    }
                    var turned = Different(all, Render("other-order"));
                    report += "another order changes " + turned + "\n";
                    Require(turned > 1000, report);
                }
                var second = new GameObject("second").AddComponent<LiberaFxPostProcessController>();
                Require(second.IsSecond && !controller.IsSecond, "A second Controller does nothing.");
                controller.enabled = second.enabled = false;
                Require(Different(plain, Render("controller-off")) == 0, "A Controller that is off is none.");
                Require(warnings == 1, "Still said once.");
                File.WriteAllText(ResultPath, report + "PASS: the materials of the engine's own post process show what the effects ask for, as the Controller lets them\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static Color32[] Render(string label)
        {
            foreach (var camera in cameras) camera.Render();
            var previous = RenderTexture.active;
            var picture = new Texture2D(Wide, High, TextureFormat.RGBA32, false);
            try
            {
                for (var side = 0; side < 2; ++side)
                {
                    RenderTexture.active = targets[side];
                    picture.ReadPixels(new Rect(Urp ? side * Wide / 2 : 0, 0, Wide / 2, High), side * Wide / 2, 0);
                }
                picture.Apply();
                LiberaTestCapture.Save(picture, label);
                return picture.GetPixels32();
            }
            finally
            {
                RenderTexture.active = previous;
                UnityEngine.Object.Destroy(picture);
            }
        }

        // The module's formula (Core/Shared/Shaders/PostModules) on the plain picture, with the values of modules.lfxp.
        static Color32[] Expected(LiberaFxPostProcessModule module, Color32[] plain)
        {
            const int width = Wide / 2;
            var gamma = QualitySettings.activeColorSpace == ColorSpace.Gamma;
            var expected = new Color32[plain.Length];
            for (var side = 0; side < 2; ++side)
            {
                var from = side * width;
                Vector3 Texel(int x, int y)
                {
                    var pixel = plain[Mathf.Clamp(y, 0, High - 1) * Wide + from + Mathf.Clamp(x, 0, width - 1)];
                    var colour = new Vector3(pixel.r, pixel.g, pixel.b) / 255;
                    return gamma ? colour : new Vector3(Mathf.GammaToLinearSpace(colour.x), Mathf.GammaToLinearSpace(colour.y), Mathf.GammaToLinearSpace(colour.z));
                }
                // As the sampler reads: V down, half way between texels at the borders of a texel.
                Vector3 At(Vector2 uv)
                {
                    float x = Mathf.Clamp01(uv.x) * width - .5f, y = (1 - Mathf.Clamp01(uv.y)) * High - .5f;
                    int left = Mathf.FloorToInt(x), low = Mathf.FloorToInt(y);
                    return Vector3.Lerp(Vector3.Lerp(Texel(left, low), Texel(left + 1, low), x - left), Vector3.Lerp(Texel(left, low + 1), Texel(left + 1, low + 1), x - left), y - low);
                }
                var place = cameras[side].WorldToViewportPoint(modules.transform.position);
                var centre = new Vector2(place.x, 1 - place.y);
                for (var y = 0; y < High; ++y)
                    for (var x = 0; x < width; ++x)
                    {
                        var uv = new Vector2((x + .5f) / width, 1 - (y + .5f) / High);
                        var middle = uv - new Vector2(.5f, .5f);
                        var colour = At(uv);
                        switch (module)
                        {
                            case LiberaFxPostProcessModule.RadialBlur:
                                for (var tap = 1; tap < 12; ++tap) colour += At(Vector2.Lerp(uv, centre, .8f * .25f * tap / 12));
                                colour /= 12;
                                break;
                            case LiberaFxPostProcessModule.ChromaticAberration:
                                var apart = middle * (.03f * Mathf.Sqrt(2));
                                colour = new Vector3(At(uv + apart).x, colour.y, At(uv - apart).z);
                                break;
                            case LiberaFxPostProcessModule.Negative:
                                colour = Vector3.Lerp(colour, Vector3.Max(Vector3.zero, Vector3.one - colour), .4f);
                                break;
                            case LiberaFxPostProcessModule.Vignette:
                                var edge = Mathf.Clamp01((middle.magnitude * Mathf.Sqrt(2) - .35f) / .65f);
                                colour *= 1 - .7f * edge * edge * (3 - 2 * edge);
                                break;
                            case LiberaFxPostProcessModule.Flash:
                                colour += new Vector3(.5f, .2f, .1f);
                                break;
                        }
                        byte Out(float value) => (byte)Mathf.RoundToInt(255 * Mathf.Clamp01(gamma ? value : Mathf.LinearToGammaSpace(value)));
                        expected[y * Wide + from + x] = new Color32(Out(colour.x), Out(colour.y), Out(colour.z), 255);
                    }
            }
            return expected;
        }

        static int Different(Color32[] a, Color32[] b)
        {
            var count = 0;
            for (var index = 0; index < a.Length; ++index)
                if (Mathf.Max(Mathf.Abs(a[index].r - b[index].r), Mathf.Abs(a[index].g - b[index].g), Mathf.Abs(a[index].b - b[index].b)) > 5) ++count;
            return count;
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Application.logMessageReceived -= Heard;
            Time.captureDeltaTime = 0;
            LiberaVisualScene.UsePipeline(previousPipeline);
            SessionState.EraseBool(UrpKey);
            if (error != null) File.WriteAllText(ResultPath, report + "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
