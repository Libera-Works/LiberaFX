using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #265 draw batching (docs/design/draw-batching.md), as Godot's draw_batching_smoke: CPU sprites drawn through the
    /// GPU sprite chain by the effects of the shared simulation share one submission per batch key. Several fountains
    /// (Procedural Material) and compositions (default material, atlas flipbook, parts) play in play mode (fixed 60 fps
    /// game time). Checks: the shared simulation draws batches holding every fountain and composition; the picture with
    /// batching on equals the picture of the same particles with batching off (time stopped: each effect alone), and the
    /// batches return when it is switched on again. Fixtures: LIBERAFX_DRAW_BATCHING_FIXTURES = the regen-fixtures.sh root.
    /// Run LiberaFx.Unity.Editor.LiberaDrawBatchingVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaDrawBatchingVerification
    {
        const string Key = "LiberaDrawBatchingVerification.Active";
        const string AtlasIdentity = "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas";
        static readonly List<string> failures = new List<string>();
        static readonly List<GameObject> objects = new List<GameObject>();
        static Camera camera;
        static RenderTexture target;
        static int frame;
        static Texture2D on;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "draw-batching-verification.txt");

        static LiberaDrawBatchingVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var root = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_BATCHING_FIXTURES");
                Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Set LIBERAFX_DRAW_BATCHING_FIXTURES.");
                Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
                Time.captureFramerate = 60;
                LiberaFxCpuSpriteBatches.Enabled = true;
                LiberaFxCpuSpriteBatches.Diagnostics = true;
                camera = new GameObject("Draw batching camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.position = new Vector3(0, 4, 16);
                camera.transform.LookAt(new Vector3(0, 1, 0));
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = new Color(0.3f, 0.3f, 0.3f, 1);
                target = new RenderTexture(576, 324, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = target;
                objects.Add(camera.gameObject);
                var atlas = new Texture2D(2, 2);
                var atlasPath = Path.Combine(root, "particle-sprite", "atlas.png");
                if (File.Exists(atlasPath)) atlas.LoadImage(File.ReadAllBytes(atlasPath));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = AtlasIdentity, texture = atlas } });
                // Fountains along x and in depth, one turned; the compositions draw at the world origin, where no fountain
                // covers them (the order between the two batches cannot change the picture). As draw_batching_smoke.gd.
                var layout = new (string file, Vector3 position, float turn)[]
                {
                    ("comparison/engine-fountain-sim-1k.lfxp", new Vector3(-4, 0, 0), 0),
                    ("comparison/engine-fountain-sim-1k.lfxp", new Vector3(0, 0, -3), 0),
                    ("comparison/engine-fountain-sim-1k.lfxp", new Vector3(4, 0, 0), 0),
                    ("comparison/engine-fountain-sim-1k.lfxp", new Vector3(2.5f, 0, 5), 0),
                    ("comparison/engine-fountain-sim-1k.lfxp", new Vector3(-6, 0, -6), 40),
                    ("particle-sprite/cpu-composition.lfxp", new Vector3(-2, 2, 1), 0),
                    ("particle-sprite/cpu-composition.lfxp", new Vector3(2, 2, 3), 0),
                };
                foreach (var (file, position, turn) in layout)
                {
                    var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(root, file)));
                    var owner = new GameObject("Draw batching " + Path.GetFileNameWithoutExtension(file));
                    owner.transform.position = position;
                    owner.transform.rotation = Quaternion.Euler(0, turn, 0);
                    owner.SetActive(false);
                    var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                    Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, file + ": configure: " + effect.LastError);
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, file + ": play: " + effect.LastError);
                    objects.Add(owner);
                }
                frame = 0;
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Step()
        {
            try
            {
                ++frame;
                if (frame == 80)
                {
                    // Time stops: the next frames draw the same particles.
                    Time.timeScale = 0;
                    return;
                }
                if (frame == 83)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                    report += "batching on: batches=" + batches + " members=" + members + "\n" + LiberaFxCpuSpriteBatches.Describe();
                    // One batch of the fountains (the turned one too: both fixtures simulate in world space, so its owner's
                    // turn changes nothing the batch keys on) and one of the compositions.
                    Check(batches == 2, "two batches (" + batches + " batches)");
                    Check(members == 7, "every draw in a batch (" + members + " members)");
                    on = Capture();
                    LiberaFxCpuSpriteBatches.Enabled = false;
                    return;
                }
                if (frame == 86)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 0, "batching off leaves no batch (" + batches + ")");
                    var off = Capture();
                    Compare("on vs off", on, off);
                    LiberaFxCpuSpriteBatches.Enabled = true;
                    return;
                }
                if (frame == 89)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 2, "the batches return (" + batches + ")");
                    Compare("on again", on, Capture());
                    Finish(null);
                }
            }
            catch (Exception error) { Finish(error); }
        }

        static Texture2D Capture()
        {
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            return image;
        }

        static void Compare(string what, Texture2D a, Texture2D b)
        {
            var p = a.GetPixels32();
            var q = b.GetPixels32();
            var differing = 0;
            var lit = 0;
            var worst = 0;
            for (var i = 0; i < p.Length; ++i)
            {
                var d = Math.Max(Math.Abs(p[i].r - q[i].r), Math.Max(Math.Abs(p[i].g - q[i].g), Math.Abs(p[i].b - q[i].b)));
                worst = Math.Max(worst, d);
                if (d > 3) ++differing;
                if (q[i].r + q[i].g + q[i].b > 3 * 90) ++lit;
            }
            report += what + ": differing=" + differing + " of " + p.Length + " worst=" + worst + " lit=" + lit + "\n";
            Check(lit > 20, what + ": the effects draw (" + lit + " lit pixels)");
            Check(differing * 1000 <= p.Length, what + ": pictures match (" + differing + " of " + p.Length + " differ, worst " + worst + ")");
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.SetBool(Key, false);
            Time.timeScale = 1;
            LiberaFxCpuSpriteBatches.Enabled = true;
            foreach (var item in objects) if (item) Object.Destroy(item);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            File.WriteAllText(ResultPath, (error == null ? "PASS\n" : "FAIL\n" + error + "\n") + report);
            if (error != null) Debug.LogError("Draw batching FAILED: " + error + "\n" + report);
            else Debug.Log("PASS: draw batching\n" + report);
            EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
