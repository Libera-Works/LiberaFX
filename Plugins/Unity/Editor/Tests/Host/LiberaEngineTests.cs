using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
#if LIBERA_UNITY_SPLINES
using Unity.Mathematics;
using UnityEngine.Splines;
#endif

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what
    /// it read. It judges nothing: Tools/Engine-Tests.py does. LIBERAFX_ENGINE_TESTS_OUTPUT has scenes.json from the
    /// runner and gets unity.builtin/&lt;scene&gt;.json, and unity.urp/ for a scene that is seen in pictures; the effects are below LIBERAFX_ENGINE_TESTS_FIXTURES.
    /// In Play mode, one frame for each step. Run LiberaFx.Unity.Editor.LiberaEngineTests.Run (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEngineTests
    {
        [Serializable] class Scenes { public Scene[] scenes; }
        [Serializable] class Scene { public string name, wrong, only; public View view, beside; public string[] shared; public Effect[] effects; public Step[] steps; }
        [Serializable] class View { public float metres, fov, fog; public float[] eye, at, up; public bool ground, white, shadows; public int size; public float[] sun; public string shows; }
        [Serializable] class Effect { public string effect, interpolate, compute, profile, whenFinished, showsTo; public bool manualRoot, plays, fluids, depth, orthographic, sameName; public string[] published, topologies, colored, glowing, halved, lit, particle; public Picture[] textures; public Shape[] meshes; public Knot[] spline; public Group[] instances; public float[] position, about, scale; public float turn; public string[] values; public ParticleSystem[] cpu, gpu, nodes; }
        [Serializable] class Picture { public string identity, rows; public bool mips, painted, streamed; public int width; public float[] texels; }
        [Serializable] class Shape { public string identity, shape; }
        [Serializable] class Knot { public float[] point, before, after; }
        [Serializable] class Group { public string role, node; public string[] values; }
        [Serializable] class ParticleSystem { public string role, node; public int capacity; }
        [Serializable] class Step { public string what, name; public int frames, of, tier; public bool onlyIds, on, rendered; public float seconds, turn; public float[] move, about; public double[] numbers;
            public int kind; public Shape[] meshes; public float[] position; public View view; public Place[] ends; public float[] scale; public string source, shared, how, answer, role; public int index; public string[] tags; public float radius, strength; public float[] channels; public Numbers[] points; public Attribute[] attributes; public Knot[] knots; }
        [Serializable] class Place { public float[] position, about; public float turn; }
        [Serializable] class Numbers { public float[] numbers; }
        [Serializable] class Attribute { public string name; public Numbers[] rows; }

        const string Key = "LiberaEngineTests.Active";
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly Dictionary<string, GameObject> others = new Dictionary<string, GameObject>(); // Point Sources and new parents
        static readonly Dictionary<string, (LiberaFxFieldReceiver receiver, Numbers[] asks)> receivers = new Dictionary<string, (LiberaFxFieldReceiver, Numbers[])>();
        static readonly Dictionary<string, Rigidbody> bodies = new Dictionary<string, Rigidbody>();
        static Camera camera, beside;
        static IEnumerator script;
        static int lastFrame;
        static string output;
        static StringBuilder reads, counts, answers;
        static readonly List<string> heard = new List<string>(), signals = new List<string>();
        static readonly Dictionary<string, LiberaFxEffectAsset> packages = new Dictionary<string, LiberaFxEffectAsset>();
        static readonly List<string> told = new List<string>(), errors = new List<string>(); // the log, and the Error events
        static void Hear(string text, string stack, LogType type) { if ((type == LogType.Warning || type == LogType.Error) && (text.Contains("LIBERA FX") || text.Contains("LiberaFx"))) lock (told) told.Add(text); }
        static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_ENGINE_TESTS_FIXTURES");

        const string NextScene = "Assets/LiberaEngineTestsNext.unity";

        static LiberaEngineTests() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            if (LiberaVisualScene.CreateUrp(out var note) == null) Debug.LogWarning("No pictures: " + note);
            UnityEditor.SceneManagement.EditorSceneManager.SaveScene(UnityEngine.SceneManagement.SceneManager.GetActiveScene(), NextScene, true);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            Time.captureDeltaTime = 1f / 60;
            camera = new GameObject("Engine tests camera").AddComponent<Camera>(); camera.allowMSAA = false; // else the project's setting mixes the colors at the edges
            camera.transform.position = new Vector3(0, 0, -20);
            camera.tag = "MainCamera";
            script = All();
            lastFrame = Time.frameCount;
            EditorApplication.update += Next;
        }

        // One step of the script for each frame; a scene with an error ends, the others still play.
        static void Next()
        {
            if (Time.frameCount == lastFrame) return;
            lastFrame = Time.frameCount;
            try { if (script.MoveNext()) return; }
            catch (Exception error) { End(error); return; }
            End(null);
        }

        static IEnumerator All()
        {
            var folder = Environment.GetEnvironmentVariable("LIBERAFX_ENGINE_TESTS_OUTPUT");
            var before = GraphicsSettings.defaultRenderPipeline;
            var scenes = JsonUtility.FromJson<Scenes>(File.ReadAllText(Path.Combine(folder, "scenes.json"))).scenes.Where(scene => string.IsNullOrEmpty(scene.only) || scene.only == "unity").ToArray();
            // Those that are seen in pictures play in both pipelines.
            foreach (var (scene, urp) in scenes.Select(scene => (scene, false)).Concat(scenes.Where(scene => scene.view.metres > 0).Select(scene => (scene, true))))
            {
                var seen = scene.view.metres > 0;
                output = Path.Combine(folder, urp ? "unity.urp" : "unity.builtin");
                Directory.CreateDirectory(output);
                var things = seen ? Studio(scene.view, urp) : null;
                if (scene.beside.metres > 0)
                {
                    beside = new GameObject("Engine tests camera beside").AddComponent<Camera>(); beside.allowMSAA = false;
                    Aim(beside, scene.beside);
                }
                if (seen) yield return null; // the pipeline is there in the next frame
                reads = new StringBuilder();
                counts = new StringBuilder();
                answers = new StringBuilder();
                lock (told) told.Clear();
                errors.Clear();
                Application.logMessageReceivedThreaded += Hear;
                var wrong = "";
                var late = LiberaGpuWork.LateLoads;
                var streaming = (QualitySettings.streamingMipmapsActive, EditorSettings.enableTextureStreamingInPlayMode);
                var play = Play(scene);
                while (true)
                {
                    try { if (!play.MoveNext()) break; }
                    catch (Exception error) { wrong = error.Message; break; }
                    yield return null;
                }
                if (wrong == "" && LiberaGpuWork.LateLoads != late) wrong = "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads.Substring(late.Length);
                foreach (var effect in effects) UnityEngine.Object.Destroy(effect.gameObject);
                effects.Clear();
                (QualitySettings.streamingMipmapsActive, EditorSettings.enableTextureStreamingInPlayMode) = streaming;
                AssetDatabase.DeleteAsset(StreamedFile);
                if (beside) UnityEngine.Object.Destroy(beside.gameObject);
                beside = null;
                foreach (var other in others.Values) UnityEngine.Object.Destroy(other);
                others.Clear();
                receivers.Clear();
                bodies.Clear();
                LiberaFxRuntimeProfile.Clear();
                Time.fixedDeltaTime = .02f;
                packages.Clear();
                LiberaFxSharedSimulation.ClearPreparedPools(); // the packages of a scene stay
                if (scene.effects.Any(effect => effect.depth)) LiberaFxSceneDepth.Release();
                Application.logMessageReceivedThreaded -= Hear;
                if (seen)
                {
                    foreach (var thing in things) UnityEngine.Object.Destroy(thing);
                    LiberaVisualScene.UsePipeline(before);
                    camera.orthographic = false;
                    camera.transform.SetPositionAndRotation(new Vector3(0, 0, -20), Quaternion.identity);
                }
                camera.enabled = true;
                Time.timeScale = 1;
                Time.captureDeltaTime = 1f / 60;
                LiberaFxQuality.Tier = -1;
                LiberaGpuCopies.LoseNext = 0;
                File.WriteAllText(Path.Combine(output, scene.name + ".json"),
                    $"{{\"error\":{Quoted(wrong)},\"reads\":{{{reads}}},\"frames\":{{{counts}}},\"answers\":{{{answers}}},\"told\":[{string.Join(",", told.Select(Quoted))}],\"errors\":[{string.Join(",", errors.Select(Quoted))}]}}");
                yield return null;
            }
        }

        // An empty black world with a sun straight above, and the camera of the pictures.
        static GameObject[] Studio(View view, bool urp)
        {
            var pipeline = urp ? LiberaVisualScene.SavedUrp() : null;
            if (urp && pipeline == null) throw new InvalidOperationException("The pictures need the Universal Render Pipeline.");
            LiberaVisualScene.UsePipeline(pipeline);
            LiberaVisualScene.GroundAndSun();
            var things = new[] { GameObject.Find("Plane"), GameObject.Find("Sun") };
            things[0].SetActive(view.ground || view.white);
            if (view.white) things[0].GetComponent<MeshRenderer>().sharedMaterial.SetColor(urp ? "_BaseColor" : "_Color", Color.white);
            things[1].SetActive(view.sun.Length > 0);
            things[1].GetComponent<Light>().shadows = view.shadows ? LightShadows.Soft : LightShadows.None;
            if (view.shadows) QualitySettings.shadowDistance = 2 * Vector3.Distance(Vector(view.eye), Vector(view.at)); // one map, over the picture alone
            if (view.sun.Length > 0) things[1].transform.rotation = Quaternion.LookRotation(Vector(view.sun), Mathf.Abs(view.sun[1]) < 0.9f ? Vector3.up : Vector3.forward);
            (RenderSettings.fog, RenderSettings.fogMode, RenderSettings.fogDensity, RenderSettings.fogColor) =
                (view.fog > 0, FogMode.Exponential, view.fog, new Color(.5f, 0, 0).gamma);
            Aim(camera, view);
            return things;
        }

        static void Aim(Camera eye, View view)
        {
            eye.clearFlags = CameraClearFlags.SolidColor;
            eye.backgroundColor = Color.black;
            eye.aspect = 1;
            eye.orthographic = view.fov <= 0;
            var away = Vector3.Distance(Vector(view.eye), Vector(view.at));
            (eye.nearClipPlane, eye.farClipPlane) = view.fov > 0 ? (Mathf.Max(.05f, away - 4 * view.metres), away + Mathf.Max(1000, 4 * view.metres)) : (.3f, 1000);
            if (view.fov > 0) eye.fieldOfView = view.fov;
            eye.orthographicSize = view.metres / 2;
            eye.transform.SetPositionAndRotation(Vector(view.eye), Quaternion.LookRotation(Vector(view.at) - Vector(view.eye), Vector(view.up)));
            if (!string.IsNullOrEmpty(view.shows) && !eye.GetComponent<LiberaFxRenderViews>()) eye.gameObject.AddComponent<LiberaFxRenderViews>().Views = new[] { view.shows };
        }

        static void TakePicture(Camera eye, int size, string name)
        {
            var image = LiberaVisualScene.Capture(eye, size, size, name);
            var rows = image.GetPixels32();   // from the bottom to the top
            var texels = new byte[size * size * 3];
            for (var y = 0; y < size; ++y)
                for (var x = 0; x < size; ++x)
                {
                    var from = rows[(size - 1 - y) * size + x];
                    var to = (y * size + x) * 3;
                    (texels[to], texels[to + 1], texels[to + 2]) = (from.r, from.g, from.b);
                }
            UnityEngine.Object.DestroyImmediate(image);
            File.WriteAllBytes(Path.Combine(output, name + ".rgb"), texels);
        }

        static void BringProfile(LiberaFxEffect effect, string text) => typeof(LiberaFxEffect).GetField("runtimeProfile", BindingFlags.NonPublic | BindingFlags.Instance)
            .SetValue(effect, text == "" ? null : new TextAsset(text) { name = effect.name });

        static LiberaFxEffect Begin(Effect wanted, bool seen)
        {
            var bytes = File.ReadAllBytes(Path.Combine(Fixtures, wanted.effect));
            if (wanted.manualRoot) bytes[28] = 0;
            // Effects of the same file share their asset, as in a game.
            if (!packages.TryGetValue(wanted.effect + bytes[28], out var asset))
            {
                asset = packages[wanted.effect + bytes[28]] = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
            }
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            const BindingFlags hidden = BindingFlags.NonPublic | BindingFlags.Instance;
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", hidden).SetValue(bindings, wanted.textures.Select(Texture).Concat(wanted.meshes.Select(Bound)).ToArray());
            typeof(LiberaFxUnityBindingAsset).GetField("materials", hidden).SetValue(bindings, wanted.colored.Select(identity => wanted.sameName ? Named(identity) : Colored(identity)).Concat(wanted.glowing.Select(Glowing)).Concat(wanted.halved.Select(Halved)).Concat(wanted.lit.Select(Lit)).Concat(wanted.particle.Select(Particle)).ToArray());
            var owner = new GameObject(wanted.effect);
            owner.transform.SetPositionAndRotation(Vector(wanted.position), Turned(wanted.turn, wanted.about));
            owner.transform.localScale = Vector(wanted.scale);
            owner.SetActive(false);
            if (wanted.spline.Length > 0) LaySpline(owner, wanted.spline, true);
            var effect = owner.AddComponent<LiberaFxEffect>();
            effects.Add(effect);
            Require(effect, effect.ConfigureForSession(asset, bindings), "Configure");
            if (seen || wanted.compute != "") effect.SkipUnseenDraws = false; // looked at, or its ribbons are read
            if (wanted.compute != "") effect.TopologyBackend = wanted.compute == "on" ? LiberaFxTopologyBackendChoice.ComputeOnly : LiberaFxTopologyBackendChoice.Parent;
            if (wanted.depth) // x and y as they are, z = 5 - z
            {
                var flat = wanted.orthographic; // 8 m wide, with the step in the upper right corner
                LiberaFxSceneDepth.SetForTest(Enumerable.Range(0, 64 * 64).Select(texel => flat && texel / 64 < 16 && texel % 64 >= 48 ? 4.5f : 5f).ToArray(), 64, 64,
                    new Matrix4x4(new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, -1, 0), new Vector4(0, 0, 5, 1)), flat ? -.25f : 1, flat ? -.25f : 1);
            }
            effect.RenderView = wanted.showsTo;
            if (wanted.profile != "") BringProfile(effect, wanted.profile);
            if (wanted.whenFinished != "") effect.WhenFinished = LiberaFxWhenFinished.Disable;
            if (wanted.interpolate != "") effect.RenderInterpolation = wanted.interpolate == "on";
            effect.Error += (_, message) => errors.Add(message);
            if (effects.Count == 1)
                effect.SignalReceived += item =>
                {
                    if (item.InstanceId != 0) return;
                    heard.Add(item.Name);
                    signals.Add("[" + string.Join(",", new[] { Quoted(item.Name) }.Concat(item.Values.Take(item.Width).Select(Number))) + "]");
                };
            owner.SetActive(true);
            if (wanted.plays) Require(effect, effect.Play(), "Play");
            return effect;
        }

        static LiberaFxUnityRenderAssetBinding Bound(Shape wanted) => new LiberaFxUnityRenderAssetBinding
        {
            assetIdentity = wanted.identity, defaultMaterials = wanted.shape == "bare" ? Array.Empty<Material>() : new[] { new Material(Shader.Find("Libera/GPU Model Unlit")) },
            mesh = wanted.shape.EndsWith("cube") || wanted.shape == "bare" ? UnityEngine.Object.Instantiate(Resources.GetBuiltinResource<Mesh>("Cube.fbx")) : wanted.shape == "plane" ? Plane() : wanted.shape == "painted" ? Painted() : Cone(),
        };

        // The model is white without a light, as its default material here.
        static LiberaFxUnityMaterialBinding Colored(string identity) => new LiberaFxUnityMaterialBinding
        {
            assetIdentity = identity, material = new Material(Shader.Find("Libera/GPU Model Unlit")), tintPropertyName = "_Color",
            parameterMappings = new[] { new LiberaFxUnityMaterialPropertyBinding { authoredName = "Color", unityPropertyName = "_Color" } }
        };

        // #613: its shader has a property with exactly the name of the parameter, so no mapping is needed.
        static LiberaFxUnityMaterialBinding Named(string identity)
        {
            var path = AssetDatabase.GetAssetPath(Shader.Find("Libera/GPU Model Unlit"));
            var source = File.ReadAllText(path).Replace("Libera/GPU Model Unlit", "Hidden/LiberaFxTests/SameName").Replace("_Color", "Color")
                .Replace("\"LiberaGpuModel.hlsl\"", "\"" + Path.GetDirectoryName(path).Replace('\\', '/') + "/LiberaGpuModel.hlsl\"");
            return new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = new Material(ShaderUtil.CreateShaderAsset(source)), tintPropertyName = "Color" };
        }

        // For a decal: black, with a grey light of its own in the decal's colour.
        static LiberaFxUnityMaterialBinding Glowing(string identity) =>
            new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = new Material(Shader.Find("Hidden/LiberaFxTests/LiberaGlowingDecal")) };

        static LiberaFxUnityMaterialBinding Lit(string identity)
        {
            var material = new Material(Shader.Find(GraphicsSettings.currentRenderPipeline ? "Universal Render Pipeline/Lit" : "Standard"));
            material.SetFloat(GraphicsSettings.currentRenderPipeline ? "_Smoothness" : "_Glossiness", 0);
            material.SetFloat("_Cull", 0); // the built-in one has one side
            return new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = material };
        }

        // Unity's own shader for particles: instanced by a procedure of its own, which does not know our rows.
        static LiberaFxUnityMaterialBinding Particle(string identity)
        {
            var material = new Material(Shader.Find(GraphicsSettings.currentRenderPipeline ? "Universal Render Pipeline/Particles/Unlit" : "Particles/Standard Unlit"));
            material.SetFloat("_Cull", 0);
            return new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = material };
        }

        static LiberaFxUnityMaterialBinding Halved(string identity)
        {
            var picture = new Texture2D(2, 1, TextureFormat.RGBA32, false) { filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp };
            picture.SetPixels(new[] { Color.white, Color.clear });
            picture.Apply();
            var material = new Material(Shader.Find("Shader Graphs/Decal"));
            material.SetTexture("Base_Map", picture);
            return new LiberaFxUnityMaterialBinding { assetIdentity = identity, material = material };
        }

        // 1 m of the ground, seen from above.
        static Mesh Plane()
        {
            var mesh = new Mesh
            {
                name = "LiberaPlane", vertices = new[] { new Vector3(-.5f, 0, -.5f), new Vector3(-.5f, 0, .5f), new Vector3(.5f, 0, .5f), new Vector3(.5f, 0, -.5f) },
                uv = new[] { Vector2.zero, Vector2.up, Vector2.one, Vector2.right }, triangles = new[] { 0, 1, 2, 0, 2, 3 }
            };
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            return mesh;
        }

        // Two strips of the ground with a vertex colour each.
        static Mesh Painted()
        {
            var corners = new[] { new Vector3(0, 0, -.5f), new Vector3(0, 0, .5f), new Vector3(.4f, 0, .5f), new Vector3(.4f, 0, -.5f) };
            var mesh = new Mesh
            {
                name = "LiberaPainted", vertices = new[] { -.5f, .1f }.SelectMany(left => corners.Select(corner => corner + new Vector3(left, 0, 0))).ToArray(),
                colors = Enumerable.Repeat(new Color(.25f, 0, 0), 4).Concat(Enumerable.Repeat(new Color(.5f, .25f, .75f), 4)).ToArray(),
                triangles = new[] { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 }
            };
            mesh.RecalculateNormals();
            return mesh;
        }

        // A 1 m cone standing on Unity's Y: apex (0, 0.5, 0), base ring of radius 0.5 at y = -0.5.
        static Mesh Cone()
        {
            const int sides = 16;
            var vertices = Enumerable.Range(0, sides).Select(index => index * Mathf.PI * 2 / sides)
                .Select(angle => new Vector3(Mathf.Cos(angle) * .5f, -.5f, Mathf.Sin(angle) * .5f)).Append(new Vector3(0, .5f, 0)).Append(new Vector3(0, -.5f, 0)).ToArray();
            var triangles = Enumerable.Range(0, sides).SelectMany(index => new[] { index, sides, (index + 1) % sides, index, (index + 1) % sides, sides + 1 }).ToArray();
            var mesh = new Mesh { name = "LiberaTipCone", vertices = vertices, triangles = triangles };
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            return mesh;
        }

        // The cells of the only fluid: the part that is water, then the speed along x and y. 2D: the part is w of the dye; 3D: z of the
        // second half of the published numbers.
        static void KeepWater(LiberaFxEffect effect, string name)
        {
            var flat = effect.RootFluidsForDiagnostics.Count > 0;
            Vector4[] motion, state;
            int width, height, depth = 1;
            if (flat)
            {
                var fluid = effect.RootFluidsForDiagnostics.Single();
                fluid.GetGridSize(out width, out height);
                (motion, state) = (new Vector4[width * height], new Vector4[width * height]);
                fluid.FieldForDiagnostics(0).GetData(motion);
                fluid.FieldForDiagnostics(2).GetData(state);
            }
            else
            {
                var volume = effect.RootVolumesForDiagnostics.Single();
                (width, height, depth) = ((int)volume.Settings.width, (int)volume.Settings.height, (int)volume.Settings.depth);
                motion = state = new Vector4[width * height * depth * 2];
                volume.Published.GetData(motion);
            }
            using var file = new BinaryWriter(File.Create(Path.Combine(output, name + ".water")));
            foreach (var size in new[] { width, height, depth }) file.Write(size);
            var cells = width * height * depth;
            for (var cell = 0; cell < cells; ++cell)
            {
                file.Write(flat ? state[cell].w : state[cells + cell].z);
                file.Write(motion[cell].x);
                file.Write(motion[cell].y);
            }
        }

        // Rows of a Unity texture go from the bottom to the top.
        static LiberaFxUnityRenderAssetBinding Texture(Picture picture)
        {
            if (picture.streamed) return Binding(picture, AssetDatabase.LoadAssetAtPath<Texture2D>(StreamedFile));
            var texture = new Texture2D(picture.width, picture.texels.Length / 4 / picture.width, TextureFormat.RGBAFloat, picture.mips, true);
            var texels = Enumerable.Range(0, picture.texels.Length / 4).Select(index => new Color(picture.texels[index * 4], picture.texels[index * 4 + 1], picture.texels[index * 4 + 2], picture.texels[index * 4 + 3])).ToArray();
            texture.SetPixels(picture.rows == "v0" ? texels : Enumerable.Range(0, texture.height).Reverse().SelectMany(row => texels.Skip(row * picture.width).Take(picture.width)).ToArray());
            texture.Apply(picture.mips);
            RenderTexture target = null;
            if (picture.painted) Graphics.Blit(texture, target = new RenderTexture(texture.width, texture.height, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear));
            return Binding(picture, target ? target : (Texture)texture);
        }

        static LiberaFxUnityRenderAssetBinding Binding(Picture picture, Texture texture) =>
            new LiberaFxUnityRenderAssetBinding { assetIdentity = picture.identity, texture = texture, defaultMaterials = new[] { new Material(Shader.Find("Hidden/LiberaFx/Verification/VertexColor")) } };

        const string StreamedFile = "Assets/LiberaStreamedPicture.png";

        /// <summary>The picture as a file of the project, each texel 128 x 128 large. Afterwards Unity has only its small copies loaded.</summary>
        static IEnumerator Stream(Picture picture)
        {
            const int times = 128;
            (QualitySettings.streamingMipmapsActive, EditorSettings.enableTextureStreamingInPlayMode) = (true, true);
            var (rows, file) = (picture.texels.Length / 4 / picture.width, new Texture2D(picture.width * times, picture.texels.Length / 4 / picture.width * times, TextureFormat.RGBA32, false, true));
            for (var y = 0; y < file.height; ++y)
                for (var x = 0; x < file.width; ++x)
                {
                    var at = ((picture.rows == "v0" ? y / times : rows - 1 - y / times) * picture.width + x / times) * 4;
                    file.SetPixel(x, y, new Color(picture.texels[at], picture.texels[at + 1], picture.texels[at + 2], picture.texels[at + 3]));
                }
            File.WriteAllBytes(StreamedFile, file.EncodeToPNG());
            UnityEngine.Object.Destroy(file);
            AssetDatabase.ImportAsset(StreamedFile, ImportAssetOptions.ForceSynchronousImport);
            var import = (TextureImporter)AssetImporter.GetAtPath(StreamedFile);
            (import.sRGBTexture, import.mipmapEnabled, import.streamingMipmaps, import.textureCompression) = (false, true, true, TextureImporterCompression.Uncompressed);
            import.SaveAndReimport();
            var texture = AssetDatabase.LoadAssetAtPath<Texture2D>(StreamedFile);
            for (var frame = 0; frame < 300 && texture.loadedMipmapLevel == 0; ++frame) yield return null;
            if (texture.loadedMipmapLevel == 0) throw new InvalidOperationException("Unity has the whole texture from the start, so the scene asks nothing");
        }

        /// <summary>The spline of this owner, which gets one if it has none.</summary>
        static void LaySpline(GameObject owner, Knot[] knots, bool closed)
        {
#if LIBERA_UNITY_SPLINES
            var spline = (owner.TryGetComponent(out SplineContainer there) ? there : owner.AddComponent<SplineContainer>()).Spline;
            spline.Clear();
            foreach (var knot in knots) spline.Add(new BezierKnot(Vector(knot.point), Vector(knot.before), Vector(knot.after), quaternion.identity), TangentMode.Broken);
            spline.Closed = closed;
#else
            throw new InvalidOperationException("Install com.unity.splines (2.0 or later) in the verification project.");
#endif
        }

        static IEnumerator Play(Scene scene)
        {
            if (!string.IsNullOrEmpty(scene.wrong)) throw new InvalidOperationException(scene.wrong);
            heard.Clear();
            signals.Clear();
            foreach (var picture in scene.effects.SelectMany(effect => effect.textures).Where(picture => picture.streamed))
                for (var loading = Stream(picture); loading.MoveNext();) yield return null;
            foreach (var wanted in scene.effects) Begin(wanted, scene.view.metres > 0);
            var first = effects[0];
            var played = 0.0;   // by the first effect, as long as nobody pauses it or starts it anew
            var warmed = 0.0;
            var shown = camera;
            var solid = scene.steps.Any(step => step.what == "box");
            foreach (var step in scene.steps)
            {
                var effect = effects[step.of];
                var result = NativeResult.Ok;
                switch (step.what)
                {
                    case "step":
                        for (var frame = 0; frame < step.frames; ++frame)
                        {
                            if (step.move != null && step.move.Length == 3)
                            {
                                var owner = effect.transform;
                                owner.position += owner.rotation * Vector(step.move);
                                owner.rotation *= Turned(step.turn, step.about);
                            }
                            Time.timeScale = step.seconds == 0 ? 0 : 1;
                            if (step.seconds != 0) Time.captureDeltaTime = step.seconds;
                            yield return null;
                            if (step.rendered && solid) shown.Render(); // no camera draws on its own here, and the depth is the one of its frame
                            if (step.rendered && beside)
                                foreach (var eye in new[] { camera, beside })
                                    UnityEngine.Object.DestroyImmediate(LiberaVisualScene.Capture(eye, 64, 64, "engine-tests-frame"));
                            if (step.rendered) AsyncGPUReadback.WaitAllRequests(); // an empty frame takes a millisecond, and what comes back many of them
                            played += step.seconds;
                            if (Math.Abs(Time.deltaTime - step.seconds) > 1e-5)
                                throw new InvalidOperationException($"The frame is {Time.deltaTime} s, not {step.seconds} s");
                            if (played == step.seconds && first.EffectTime - played > .1) warmed = first.EffectTime - played;   // a Warmup, in the first frame
                            // #632: the time that a fixed step says it has dropped, in a frame longer than its most steps, is not missing.
                            var dropped = first.IsPlaying && first.PlayingHost is { } host && host.GetFixedStepInfo(out var steps) == NativeResult.Ok ? steps.droppedSeconds : 0;
                            var behind = played + warmed - dropped - first.EffectTime;   // an effect with a fixed step waits for the next one
                            if (first.IsPlaying && (behind < -2e-4 || behind > 1.0 / 30))
                                throw new InvalidOperationException($"The frames are {played} s, the effect has played {first.EffectTime} s. {first.LastError}");
                        }
                        break;
                    case "place":
                        effect.transform.SetPositionAndRotation(Vector(step.position), Turned(step.turn, step.about));
                        if (step.scale.Length > 0) effect.transform.localScale = Vector(step.scale);
                        break;
                    case "giveMeshes":
                        var given = (LiberaFxUnityBindingAsset)typeof(LiberaFxEffect).GetField("engineBindings", BindingFlags.NonPublic | BindingFlags.Instance).GetValue(effect);
                        typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(given, given.RenderAssets.Concat(step.meshes.Select(Bound)).ToArray());
                        break;
                    case "reportJump": effect.ReportOwnerJump(step.kind); break;
                    case "reportDiscontinuity":
                        var ends = step.ends.Select(end => Matrix4x4.TRS(Vector(end.position), Turned(end.turn, end.about), Vector3.one)).ToArray();
                        effect.ReportOwnerDiscontinuity(ends[0], ends[1], step.kind);
                        break;
                    case "newParent":
                        var parent = others["parent " + others.Count] = new GameObject("New parent");
                        parent.transform.SetPositionAndRotation(Vector(step.position), Turned(step.turn, step.about));
                        effect.transform.SetParent(parent.transform, false);
                        effect.transform.SetLocalPositionAndRotation(Vector3.zero, Quaternion.identity);
                        break;
                    case "carry":
                        effect.transform.parent.SetParent((others["hand " + others.Count] = new GameObject("Hand")).transform, true);
                        break;
                    case "publish": Publish(step); break;
                    case "moveSource": others[step.source].transform.position = Vector(step.position); break;
                    case "removeSource":
                        UnityEngine.Object.Destroy(others[step.source]);
                        others.Remove(step.source);
                        break;
                    case "fieldSource":
                        var field = (others[step.source] = new GameObject(step.source)).AddComponent<LiberaFxFieldSource>();
                        field.transform.position = Vector(step.position);
                        field.tags.AddRange(step.tags);
                        field.radius = step.radius;
                        field.strength = step.strength;
                        field.channels = new Vector4(step.channels[0], step.channels[1], step.channels[2], step.channels[3]);
                        break;
                    case "changeField":
                        var changed = others[step.source].GetComponent<LiberaFxFieldSource>();
                        changed.enabled = step.on;
                        changed.ignoredEffects.Clear();
                        if (step.index >= 0) changed.ignoredEffects.Add(effects[step.index]);
                        changed.bones.Clear();
                        if (step.kind == 1)
                        {
                            var bone = others[step.source + " bone"] = new GameObject("Palm");
                            bone.transform.position = Vector(step.position);
                            changed.bones.Add(bone.transform);
                        }
                        else if (step.kind == 2) changed.bones.Add(null);
                        break;
                    case "receiver":
                        var receiver = (others[step.source] = new GameObject(step.source)).AddComponent<LiberaFxFieldReceiver>();
                        receiver.tags.AddRange(step.tags);
                        receivers[step.source] = (receiver, step.points);
                        break;
                    case "body":
                        var body = bodies[step.source] = (others[step.source] = new GameObject(step.source)).AddComponent<Rigidbody>();
                        body.gameObject.AddComponent<SphereCollider>().radius = .25f;
                        body.transform.position = Vector(step.position);
                        (body.mass, body.useGravity, body.linearDamping, body.sleepThreshold) = (5, false, 0, 0);
                        body.centerOfMass = Vector(step.scale);
                        if (step.tags.Length == 0) break;
                        var feels = body.gameObject.AddComponent<LiberaFxFieldReceiver>();
                        feels.tags.AddRange(step.tags);
                        feels.forceScale = 0;
                        receivers[step.source] = (feels, Array.Empty<Numbers>());
                        break;
                    case "physicsRate": Time.fixedDeltaTime = 1f / step.frames; break;
                    case "water": KeepWater(effect, scene.name + "." + step.name); break;
                    case "sun": GameObject.Find("Sun").transform.rotation = Quaternion.LookRotation(Vector(step.position)); break;
                    case "picture":
                        TakePicture(camera, scene.view.size, scene.name + "." + step.name);
                        if (beside) TakePicture(beside, scene.beside.size, scene.name + "." + step.name + " beside");
                        break;
                    case "look": Aim(step.on ? beside : camera, step.view); break;
                    case "spline": LaySpline(effect.gameObject, step.knots, step.on); break;
                    case "camera": camera.enabled = step.on; break;
                    case "finish": Require(effect, effect.Finish(step.seconds), "Finish"); break;
                    case "stop": Require(effect, effect.Stop(), "Stop"); break;
                    case "restart":
                        result = effect.Restart();
                        if (effect == first) played = 0;
                        break;
                    case "pause":
                        Require(effect, step.on ? effect.Pause() : effect.Resume(), "Pause");
                        if (effect == first) played = double.NaN;
                        break;
                    case "timeScale":
                        effect.TimeScale = step.seconds;
                        if (effect == first) played = double.NaN;
                        break;
                    case "interpolate": effect.RenderInterpolation = step.on; break;
                    case "tier": LiberaFxQuality.Tier = step.tier; break;
                    case "lose": LiberaGpuCopies.LoseNext = step.frames; break;
                    case "box":
                        var box = others["box " + others.Count] = GameObject.CreatePrimitive(PrimitiveType.Cube);
                        box.transform.position = Vector(step.position);
                        box.transform.localScale = Vector(step.scale);
                        // A primitive's own material is the built-in pipeline's; URP would not draw it into the depth.
                        if (GraphicsSettings.currentRenderPipeline != null) box.GetComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Lit"));
                        break;
                    case "changeScene":
                        foreach (var kept in UnityEngine.SceneManagement.SceneManager.GetActiveScene().GetRootGameObjects()) UnityEngine.Object.DontDestroyOnLoad(kept);
                        UnityEditor.SceneManagement.EditorSceneManager.LoadSceneInPlayMode(NextScene, new UnityEngine.SceneManagement.LoadSceneParameters(UnityEngine.SceneManagement.LoadSceneMode.Single));
                        break;
                    case "effectCamera":
                        var own = new GameObject("Engine tests camera of an effect " + step.of).AddComponent<Camera>();
                        own.enabled = false;
                        others[own.name] = own.gameObject;
                        Aim(own, step.view);
                        effect.EffectCameraOverride = own;
                        break;
                    case "otherCamera":
                        camera.enabled = false;
                        var next = new GameObject("Engine tests other camera") { tag = "MainCamera" }.AddComponent<Camera>();
                        others[next.name] = next.gameObject;
                        Aim(next, step.view);
                        shown = next;
                        break;
                    case "profile": BringProfile(effect, step.source); break;
                    case "takeOut": effect.gameObject.SetActive(!step.on); break;
                    case "losePackage":
                        typeof(LiberaFxEffect).GetField("package", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(effect, null);
                        break;
                    case "unload":
                        var held = typeof(LiberaFxEffect).GetField("package", BindingFlags.NonPublic | BindingFlags.Instance);
                        var gone = (LiberaFxEffectAsset)held.GetValue(effect);
                        foreach (var other in effects.Where(other => ReferenceEquals(held.GetValue(other), gone))) held.SetValue(other, null);
                        packages.Remove(packages.First(item => item.Value == gone).Key);
                        UnityEngine.Object.DestroyImmediate(gone);
                        break;
                    case "countPools": result = (NativeResult)LiberaFxPreparedPools.Statistics.Pools; break;
                    case "prepare":
                        typeof(LiberaFxEffect).GetField("preparedHostCapacity", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(effect, step.frames);
                        result = effect.Prewarm();
                        break;
                    case "play":
                        result = effect.Play();
                        if (effect == first) played = 0;
                        break;
                    case "setPlace":
                        var place = Vector(step.position);
                        result = step.how != "direction" ? effect.SetProperty(step.name, place)
                            : effect.SetPropertySpatial(step.name, SpatialValueKind.Direction, new double[] { place.x, place.y, place.z });
                        break;
                    case "set": result = effect.SetProperty(step.name, step.numbers); break;
                    case "clear": result = step.name == "" ? effect.ClearProperties() : effect.ClearProperty(step.name); break;
                    case "setInitial": result = effect.SetInitialProperty(step.name, step.numbers); break;
                    case "clearInitial": result = effect.ClearInitialProperty(step.name); break;
                    case "setInstance":
                        var group = Container(scene.effects[0].instances.First(item => item.role == step.role));
                        var living = Instances(effect, group);
                        var (id, generation) = step.index >= 0 ? living[step.index] : (living.Max(item => item.id) + 100, living[0].generation);
                        result = effect.SetInstanceProperty(generation, group, id, step.name, step.numbers);
                        break;
                    case "signalAt": result = effect.SendSignal(step.name, Vector(step.position)); break;
                    case "signal": result = step.numbers.Length > 0 ? effect.SendSignal(step.name, step.numbers) : effect.SendSignal(step.name); break;
                    case "untilFinished":
                        var frames = 0;
                        (Time.timeScale, Time.captureDeltaTime) = (1, 1f / 60); // a step may have stopped the time
                        for (; effect.State != LiberaFxEffectState.Finished && frames < step.frames; ++frames) yield return null;
                        counts.Append(counts.Length > 0 ? "," : "").Append($"{Quoted(step.name)}:{frames}");
                        break;
                    case "read": Read(scene, step); break;
                    default: throw new InvalidOperationException("This player does not know the step " + step.what);
                }
                if (string.IsNullOrEmpty(step.answer)) Require(effect, result, step.what + " " + step.name);
                else answers.Append(answers.Length > 0 ? "," : "").Append($"{Quoted(step.answer)}:{(int)result}");
            }
        }

        static void Read(Scene scene, Step step)
        {
            var states = new List<string>();
            var systems = new List<string>();
            var births = new List<string>();
            var gpuSystems = new List<string>();
            var published = new List<string>();
            var instances = new List<string>();
            var topologies = new List<string>();
            var blended = new List<string>();
            for (var index = 0; index < effects.Count; ++index) Read(effects[index], scene.effects[index], step.onlyIds, states, systems, births, gpuSystems, published, instances, topologies, blended);
            // One without places feels now what it feels in a step of the physics.
            foreach (var item in receivers.Values.Where(item => !item.asks.Any())) item.receiver.SendMessage("FixedUpdate");
            var felt = receivers.Select(item => Quoted(item.Key) + ":[" + string.Join(",", item.Value.asks.Select(ask => item.Value.receiver.QueryAt(Vector(ask.numbers)))
                .DefaultIfEmpty(item.Value.receiver.LastSample).Select(sample =>
            {
                return Row(sample.count, sample.influence, sample.force.x, sample.force.y, sample.force.z);
            })) + "]");
            reads.Append(reads.Length > 0 ? "," : "")
                .Append($"{Quoted(step.name)}:{{\"effects\":[{string.Join(",", states)}],\"heard\":[{string.Join(",", heard.Select(Quoted))}],\"signals\":[{string.Join(",", signals)}],\"published\":{{{string.Join(",", published)}}},\"instances\":{{{string.Join(",", instances)}}},\"births\":{{{string.Join(",", births)}}},\"topologies\":{{{string.Join(",", topologies)}}},\"blended\":{{{string.Join(",", blended)}}},\"felt\":{{{string.Join(",", felt)}}},\"bodies\":{{{string.Join(",", bodies.Select(item => Quoted(item.Key) + ":" + Row(item.Value.linearVelocity.x, item.Value.linearVelocity.y, item.Value.linearVelocity.z)))}}},\"pushes\":{LiberaFxSharedSimulation.LastPhysicsEventCount},\"shared\":{{{string.Join(",", scene.shared.Select(name => Quoted(name) + ":" + Stats(name)))}}},\"dangling\":[{string.Join(",", LiberaFxPointSource.GetUnpublishedSharedPointNames().Select(Quoted))}],\"cpu\":{{{string.Join(",", systems)}}},\"gpu\":{{{string.Join(",", gpuSystems)}}}}}");
        }

        // How often particles and cells came back for World Fields and Particle Fields, and the seconds that each fluid has simulated.
        static string Received(LiberaFxEffect effect, bool asked)
        {
            var particles = asked ? effect.GpuParticles() : Array.Empty<LiberaGpuParticleRuntime>();
            var flat = asked ? effect.RootFluidsForDiagnostics.Concat(effect.GroupFluidsForDiagnostics()).ToArray() : null;
            var volumes = asked ? effect.RootVolumesForDiagnostics.Concat(effect.GroupVolumesForDiagnostics()).ToArray() : null;
            IEnumerable<uint> Deliveries(uint kind) => particles.Select(gpu => Enumerable.Range(0, gpu.SourceCount).Select(gpu.Source).FirstOrDefault(source => source.kind == kind))
                .Where(source => source != null).Select(source => source.State.deliveries);
            var points = !asked ? Array.Empty<uint>() : volumes.Where(volume => volume.CellsSource != null).Select(volume => volume.CellsSource.State.deliveries)
                .Concat(Deliveries(LiberaNative.LIBERA_GPU_SOURCE_POINTS)).ToArray();
            var gathers = Deliveries(LiberaNative.LIBERA_GPU_SOURCE_PARTICLE_GRID);
            var simulated = asked ? flat.Select(fluid => (double)fluid.SimulationTime).Concat(volumes.Select(volume => (double)volume.SimulationTime)) : Array.Empty<double>();
            return $"\"points\":[{string.Join(",", points)}],\"gathers\":[{string.Join(",", gathers)}],\"simulated\":[{string.Join(",", simulated.Select(Number))}],";
        }

        // The vertices of the ribbons that a topology joins, and where it was made.
        static string Joined(LiberaFxEffect effect, bool asked)
        {
            var vertices = new List<float>();
            var status = asked ? effect.TopologyRibbons(vertices) : default;
            return $"\"ribbons\":{Quoted(Convert.ToBase64String(MemoryMarshal.AsBytes(vertices.ToArray().AsSpan()).ToArray()))},\"joined\":[{status.computeUpdates},{status.cpuUpdates}],";
        }

        static void Read(LiberaFxEffect effect, Effect wanted, bool onlyIds, List<string> states, List<string> systems, List<string> births, List<string> gpuSystems,
            List<string> published, List<string> instances, List<string> topologies, List<string> blended)
        {
            var alive = effect.IsPlaying;
            var values = wanted.values.Select(name => Quoted(name) + ":" + (effect.TryGetProperty(name, out double[] numbers) ? Row(numbers) : "[]"));
            var nodes = wanted.nodes.Select(item =>
            {
                Require(effect, effect.ReadRootValue(item.node, out var value), "Read the node " + item.role);
                return Quoted(item.role) + ":" + Row(value.X, value.Y, value.Z, value.W);
            }).ToArray();
            var fields = !wanted.fluids || !alive ? Array.Empty<string>() : effect.RootFluidsForDiagnostics.Concat(effect.GroupFluidsForDiagnostics()).Select(item => ("Fluid 2D", item.FluidField))
                .Concat(effect.RootVolumesForDiagnostics.Concat(effect.GroupVolumesForDiagnostics()).Select(item => ("Fluid 3D", item.FluidField))).Where(item => item.FluidField != null)
                .Select(item => $"{{\"kind\":{Quoted(item.Item1)},\"grids\":{item.FluidField.GridsMade},\"deliveries\":{item.FluidField.Source.State.deliveries},\"speed\":{Number(LiberaNative.libera_gpu_source_fastest(item.FluidField.Source.Handle))},\"texture\":0}}").ToArray();
            states.Add($"{{\"particles\":{effect.Statistics?.CpuParticles ?? 0},\"draws\":{effect.DrawsForDiagnostics},\"unborn\":{effect.Statistics?.Counters.Single(counter => counter.Id == "gpuEventSpawns").Value ?? 0},\"drawn\":{effect.RenderStatistics.uploadedVertices - HiddenRibbons(effect)},\"fluids\":[{string.Join(",", fields)}],{Received(effect, wanted.fluids && alive)}{Joined(effect, wanted.compute != "" && alive)}\"playing\":{(alive ? "true" : "false")},\"error\":{Quoted(effect.LastError ?? "")},\"time\":{Number(effect.EffectTime)},\"blend\":{Number(effect.RenderBlend)},\"together\":{effect.LastSimulationBatchSize},\"values\":{{{string.Join(",", values)}}},\"nodes\":{{{string.Join(",", nodes)}}}}}");
            foreach (var group in wanted.instances)
                instances.Add(Quoted(group.role) + ":[" + string.Join(",", Instances(effect, Container(group)).Select(item => "{" + string.Join(",", group.values.Select(name =>
                    Quoted(name) + ":" + (effect.GetInstanceProperty(item.generation, Container(group), item.id, name, out double[] numbers) == NativeResult.Ok ? Row(numbers) : "[]"))) + "}")) + "]");
            if (!alive) published.AddRange(wanted.published.Select(role => Quoted(role) + ":[]"));
            foreach (var system in wanted.cpu)
            {
                if (!alive) { systems.Add(Quoted(system.role) + ":[]"); continue; }
                var node = new NativeSignal(system.node).Id;
                Require(effect, effect.InspectCpuParticleCount(node, out var count), "Count the CPU particles");
                var rows = new List<string>();
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect, effect.InspectCpuParticle(node, index, out var cpu), "Read a CPU particle");
                    rows.Add(onlyIds ? Row(cpu.id) : Row(cpu.id, cpu.PositionX, cpu.PositionY, cpu.PositionZ, cpu.ColorR, cpu.ColorG, cpu.ColorB, cpu.ColorA, cpu.SizeX, cpu.SizeY));
                }
                systems.Add($"{Quoted(system.role)}:[{string.Join(",", rows)}]");
            }
            var left = effect.GpuParticles().ToList();
            foreach (var system in wanted.gpu)
            {
                if (!alive) { gpuSystems.Add(Quoted(system.role) + ":[]"); continue; }
                var gpu = left.FirstOrDefault(item => system.capacity == 0 || item.Capacity == system.capacity);
                if (gpu == null) throw new InvalidOperationException($"no GPU system of {system.capacity} particles");
                left.Remove(gpu);
                if (gpu.HasEventSpawn)
                {
                    var words = gpu.ReadSpawnStateForTest();
                    births.Add($"{Quoted(system.role)}:[{words[3]},{words[8]},{words[5]}]");
                }
                var particles = new LiberaGpuParticle[gpu.Capacity];
                gpu.ReadbackForDiagnostics(particles);
                var rows = new List<string>();
                for (var slot = 0; slot < particles.Length; ++slot)
                {
                    if (!particles[slot].Alive) continue;
                    var (p, c, s, v) = (particles[slot].Position, particles[slot].Color, particles[slot].Size, particles[slot].Velocity);
                    rows.Add(onlyIds ? Row(slot + 1) : Row(slot + 1, p.x, p.y, p.z, c.x, c.y, c.z, c.w, s.x, s.y, v.x, v.y, v.z));
                }
                gpuSystems.Add($"{Quoted(system.role)}:[{string.Join(",", rows)}]");
                if (wanted.topologies.Contains(system.role))
                {
                    topologies.Add(Quoted(system.role) + ":[" + string.Join(",", Enumerable.Range(0, gpu.TopologyCount).Select(index =>
                    {
                        if (!gpu.ReadTopologyForTest(index, int.MaxValue, out var counters, out var points)) throw new InvalidOperationException("Read the joined line of " + system.role);
                        var numbers = "[" + string.Join(",", counters.Take(6)) + "]";
                        return $"{{\"counters\":{numbers},\"drawn\":{numbers},\"points\":{Quoted(Convert.ToBase64String(MemoryMarshal.AsBytes(points.AsSpan()).ToArray()))}}}";
                    })) + "]");
                    if (gpu.ReadRenderBlendForTest(out _, out var words))
                        blended.Add(Quoted(system.role) + ":[" + string.Join(",", MemoryMarshal.Cast<float, LiberaGpuParticle>(words).ToArray().Where(particle => particle.Alive)
                            .Select(particle => Row(particle.Position.x, particle.Position.y, particle.Position.z))) + "]");
                }
                if (wanted.published.Contains(system.role))
                    published.Add(Quoted(system.role) + ":[" + string.Join(",", Enumerable.Range(0, gpu.PointSetPublishCount).Select(index => Published(gpu, gpu.PointSetPublish(index)))) + "]");
            }
        }

        // What the system has published, and what Core makes of the same particles.
        static string Published(LiberaGpuParticleRuntime gpu, LiberaGpuPointSetPublish publish)
        {
            var region = new uint[publish.Payload.regionWords];
            uint[] reference;
            var made = NativeResult.Ok;
            if (publish.Payload.IsTopology)
            {
                gpu.SnapshotPointSets(); // the region and the buffers it is made from, read at the same moment
                if (!gpu.Topology((int)publish.Payload.topology).ReadBuffersForTest(out var points, out var segments, out var counters)) throw new InvalidOperationException("No joined line was built");
                var slots = (int)publish.Payload.slots;
                made = NativeInstance.ReferencePointSetTopology(points.Take(slots * 12).ToArray(), counters[0], segments.Take(slots).ToArray(), Math.Min(counters[1], (uint)slots),
                    publish.Payload.points, publish.Payload.primitives, out reference);
            }
            else
            {
                var particles = new LiberaGpuParticle[gpu.Capacity * publish.Payload.Copies];
                if (publish.Payload.EventKinds != 0) gpu.SnapshotEventsForTest(publish, particles);
                else
                {
                    gpu.SnapshotPointSets();
                    gpu.ReadbackForDiagnostics(particles);
                }
                made = NativeInstance.ReferencePointSetParticles(particles, publish.Payload.points, out reference, publish.Payload.events);
            }
            publish.Region.GetData(region);
            if (made != NativeResult.Ok) throw new InvalidOperationException("Core makes no points of these particles");
            var words = region[0] == 0 && reference[0] == 0 && region.Length == reference.Length ? 8 : int.MaxValue;
            return $"{{\"events\":{publish.Payload.events},\"joined\":{(publish.Payload.IsTopology ? "true" : "false")},\"primitives\":{publish.Payload.primitives},\"points\":{publish.Payload.points},\"queued\":{publish.State.deliveries + publish.State.pending},\"handedOver\":{publish.State.deliveries},\"region\":{Bytes(region, words)},\"reference\":{Bytes(reference, words)}}}";
        }

        static string Bytes(uint[] words, int most)
        {
            var bytes = new byte[Math.Min(words.Length, most) * 4];
            Buffer.BlockCopy(words, 0, bytes, 0, bytes.Length);
            return Quoted(Convert.ToBase64String(bytes));
        }

        // The 16 bytes of the id as they stand in the package.
        static byte[] Container(Group group) => Enumerable.Range(0, 16).Select(index => Convert.ToByte(group.node.Replace("-", "").Substring(index * 2, 2), 16)).ToArray();

        static List<(ulong id, ulong generation)> Instances(LiberaFxEffect effect, byte[] container)
        {
            var found = new List<(ulong, ulong)>();
            for (var id = 1UL; id < 65; ++id)
                if (effect.GetInstanceTarget(container, id, out var generation) == NativeResult.Ok && generation != 0) found.Add((id, generation));
            return found;
        }

        static string Stats(string name)
        {
            LiberaFxPointSource.GetSharedPointStats(name, out var stats);
            return Row(stats.publishers, stats.points, stats.readers);
        }

        static void Publish(Step step)
        {
            var owner = others[step.source] = new GameObject(step.source);
            owner.transform.position = Vector(step.position);
            var source = owner.AddComponent<LiberaFxPointSource>();
            source.sharedName = step.shared;
            var points = step.points.Select(point => Vector(point.numbers)).ToList();
            if (step.how == "world") source.SetWorldPoints(points);
            else if (step.how == "local") source.localPoints = points.Select(point => point - owner.transform.position).ToList();
            else
            {
                source.includeChildren = true;
                foreach (var point in points)
                {
                    var child = new GameObject("point").transform;
                    child.SetParent(owner.transform, false);
                    child.position = point;
                }
            }
            foreach (var attribute in step.attributes)
                source.SetPointAttribute(attribute.name, attribute.rows.Select(row =>
                {
                    var n = row.numbers;
                    if (attribute.name != "Rotation") return new Vector4(n[0], n.Length > 1 ? n[1] : 0, n.Length > 2 ? n[2] : 0, 0);
                    var turn = Turned(n[0], new[] { n[1], n[2], n[3] });
                    return new Vector4(turn.x, turn.y, turn.z, turn.w);
                }));
        }

        static Quaternion Turned(float degrees, float[] about) => Quaternion.AngleAxis(degrees, Vector(about).normalized);

        static string Number(double value) => value.ToString("R", CultureInfo.InvariantCulture);

        static string Row(params double[] values) => "[" + string.Join(",", values.Select(Number)) + "]";

        // The mesh of a CPU ribbon that is off keeps its last strip, and the statistics count it.
        static long HiddenRibbons(LiberaFxEffect effect) =>
            effect.InspectDrawVisibility().Any(entry => entry.kind == "cpuRibbon" && entry.state == LiberaFxDrawVisibility.State.Off)
                ? Resources.FindObjectsOfTypeAll<Mesh>().Where(mesh => mesh.name == "Ribbon").Sum(mesh => (long)mesh.vertexCount) : 0;

        static string Quoted(string text) => "\"" + text.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\r", "").Replace("\n", "\\n") + "\"";

        static Vector3 Vector(float[] numbers) => new Vector3(numbers[0], numbers[1], numbers[2]);

        static void Require(LiberaFxEffect effect, NativeResult result, string what)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException($"{what}: {result}. {effect.LastError}");
        }

        static void End(Exception error)
        {
            EditorApplication.update -= Next;
            SessionState.EraseBool(Key);
            if (error != null) Debug.LogException(error);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
