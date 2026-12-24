using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Pairs of plays that must give the same picture (Tests/PlacedPicturesFixture.cs, --effect-node-fixtures), as Godot's
    /// placed_pictures_smoke and Unreal's Libera.Runtime.PlacedPictures.
    /// #377: an effect with Point Sets, topologies or constraints whose owner stands at a place, and the same effect in an Effect
    /// node whose Matrix is that place. #408: a half transparent ribbon of a GPU particle at the origin and 1000 m from it,
    /// without dots where its pieces meet. Set LIBERAFX_EFFECT_NODE_FIXTURES. Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPlacedPicturesVerification
    {
        const string Key = "LiberaPlacedPicturesVerification.Active";
        const string AssetPath = "Assets/LiberaPlacedPicturesVerification.lfxp";
        const int Size = 640;
        static string directory, report;
        static string[][] lines;
        static int line, startFrame;
        static LiberaFxEffect effect;
        static Camera camera;
        static float[] first;
        static bool failed;

        static LiberaPlacedPicturesVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                directory = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_EFFECT_NODE_FIXTURES.");
                lines = File.ReadAllLines(Path.Combine(directory, "placed-pictures.txt")).Select(text => text.Split(' ')).ToArray();
                Require(lines.Length >= 3 && lines.Length % 3 == 0, "placed-pictures.txt names pairs.");
                camera = new GameObject("Placed pictures camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                camera.aspect = 1;
                camera.fieldOfView = 40;
                var light = new GameObject("Placed pictures light").AddComponent<Light>();
                light.type = LightType.Directional;
                light.transform.rotation = Quaternion.Euler(90, 0, 0);
                RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
                RenderSettings.ambientLight = Color.black;
                report = "";
                failed = false;
                line = 1;
                Play();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static string[] Setup => lines[line / 3 * 3];

        // The play that `line` names, seen from behind and above.
        static void Play()
        {
            var words = lines[line];
            var target = Place(words, 5) + Place(Setup, 4);
            var down = 25 * Mathf.Deg2Rad;
            var distance = Number(Setup[3]) / (2 * Mathf.Tan(20 * Mathf.Deg2Rad));
            camera.transform.position = target + distance * new Vector3(0, Mathf.Sin(down), -Mathf.Cos(down));
            camera.transform.LookAt(target);
            // Imported like a project asset: the importer prepares its procedural resources.
            File.WriteAllBytes(AssetPath, File.ReadAllBytes(Path.Combine(directory, words[1])));
            AssetDatabase.ImportAsset(AssetPath, ImportAssetOptions.ForceSynchronousImport);
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(AssetPath);
            Require(asset, words[1] + " did not import.");
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings,
                words.Skip(8).Select(id => new LiberaFxUnityGpuProgramBinding { nodeId = id, spawnRate = 0, sizeScale = 1 }).ToArray());
            var owner = new GameObject(words[1]);
            owner.transform.position = Place(words, 2);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + words[1] + ": " + effect.LastError);
            effect.SkipUnseenDraws = false;
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + words[1] + ": " + effect.LastError);
            startFrame = Time.frameCount;
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount < startFrame + (int)Number(Setup[2])) return;
                var label = $"{Setup[1]}-{line % 3}";
                Require(string.IsNullOrEmpty(effect.LastError), label + " has no error: " + effect.LastError);
                var picture = Picture(label);
                report += $"{label} at {effect.EffectTime:F3} s; ";
                Object.DestroyImmediate(effect.gameObject);
                if (line % 3 == 1) first = picture;
                else Compare(Setup[1], first, picture);
                line += line % 3 == 1 ? 1 : 2;
                if (line < lines.Length) Play();
                else Finish(failed ? new InvalidOperationException("The pictures differ: " + report) : null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Compare(string name, float[] a, float[] b)
        {
            var covered = Enumerable.Range(0, a.Length).Count(at => Math.Max(a[at], b[at]) > .1f);
            var different = Enumerable.Range(0, a.Length).Count(at => Math.Abs(a[at] - b[at]) > .1f);
            int dots = Dots(a), otherDots = Dots(b);
            var result = $"{name}: {covered} pixels drawn, {different} differ, dots {dots} and {otherDots}";
            Debug.Log("PLACED PICTURES " + result);
            report += result + "\n";
            failed |= covered <= 300 || different * 50 > covered || otherDots > dots + 10;
        }

        // Pixels far darker or far brighter than all four neighbours, inside the shape.
        static int Dots(float[] picture)
        {
            var dots = 0;
            for (var y = 1; y < Size - 1; ++y)
                for (var x = 1; x < Size - 1; ++x)
                {
                    var at = y * Size + x;
                    var low = Math.Min(Math.Min(picture[at - 1], picture[at + 1]), Math.Min(picture[at - Size], picture[at + Size]));
                    var high = Math.Max(Math.Max(picture[at - 1], picture[at + 1]), Math.Max(picture[at - Size], picture[at + Size]));
                    if (low > .1f && (picture[at] < low - .08f || picture[at] > high + .08f)) ++dots;
                }
            return dots;
        }

        // The largest colour channel of each pixel, 0 to 1.
        static float[] Picture(string label)
        {
            var target = new RenderTexture(Size, Size, 24);
            var pixels = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, label);
                return pixels.GetPixels32().Select(pixel => Math.Max(pixel.r, Math.Max(pixel.g, pixel.b)) / 255f).ToArray();
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
            }
        }

        static Vector3 Place(string[] words, int at) => new(Number(words[at]), Number(words[at + 1]), Number(words[at + 2]));
        static float Number(string text) => float.Parse(text, CultureInfo.InvariantCulture);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            AssetDatabase.DeleteAsset(AssetPath);
            if (error != null) Debug.LogError("Placed pictures FAILED: " + error);
            else Debug.Log("PASS: Unity draws placed effects like the ones that stand there, and a ribbon 1000 m away like a near one\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
