using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #455 (docs/design/fluid-fields.md): a Flow Map is a fluid that stands still, made once for each of its readers. In
    /// "flow-map-many" one Spawnable Group is started 20 times at once and each instance has its own Flow Map; it plays a second time
    /// with every first read-back lost, which is made again. In "flow-map-again" the only reader is a group that ends after 1.5 s and
    /// starts again after 3 s: it reads the second time too. Same expectations as Unreal's Libera.Runtime.FlowMap and Godot's
    /// flow_map_smoke. Fixtures: CommentImageSmokeTests --world-field-fixtures DIR; set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFlowMapVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFlowMapVerification
    {
        const string Key = "LiberaFlowMapVerification.Active";
        const int Groups = 20;
        const double LimitSeconds = 60; // only stops a run whose readback never lands
        static readonly (string Name, int Fields, int Deliveries, int Lose, float Seconds)[] rounds =
        {
            ("flow-map-many", Groups, 1, 0, 1), ("flow-map-many", Groups, 1, Groups, 1), ("flow-map-again", 1, 2, 0, 3.4f)
        };
        static LiberaFxEffect effect;
        static string directory, report = "";
        static int round;
        static float startTime;
        static double startRealtime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "flow-map-verification.txt");

        static LiberaFlowMapVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureDeltaTime = 1f / 60f;
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                var camera = new GameObject("Flow Map camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -10);
                camera.tag = "MainCamera";
                Play();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Play()
        {
            var texture = new Texture2D(2, 2, TextureFormat.RGBAFloat, false, true);
            texture.SetPixels(new[] { new Color(.75f, .875f, 0), new Color(.25f, .875f, 0), new Color(.75f, .125f, 0), new Color(.25f, .125f, 0) });
            texture.Apply(false);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            bindings.GetType().GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, new[]
                { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Game/FX/T_FlowMapFixture.T_FlowMapFixture", texture = texture } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, rounds[round].Name + ".lfxp")));
            var owner = new GameObject(rounds[round].Name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            LiberaFluidFieldReadback.LoseNext = rounds[round].Lose;
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            startTime = Time.time;
            startRealtime = EditorApplication.timeSinceStartup;
        }

        static void Check()
        {
            try
            {
                var (name, count, deliveries, lose, seconds) = rounds[round];
                Require(string.IsNullOrEmpty(effect.LastError), name + " has no error: " + effect.LastError);
                if (Time.time - startTime < seconds) return;
                var fields = effect.RootFluidsForDiagnostics.Concat(effect.GroupFluidsForDiagnostics()).Select(fluid => fluid.FluidField)
                    .Where(field => field != null).ToArray();
                var line = $"{name}, {lose} lost: {fields.Length} Flow Maps, read back {string.Join(" ", fields.Select(field => field.Deliveries))}\n";
                Require(fields.Length == count, "Every group has its Flow Map: " + line);
                // What was asked for comes back a few frames late, however many a busy machine plays meanwhile.
                if (fields.Any(field => field.Deliveries < deliveries) && EditorApplication.timeSinceStartup - startRealtime < LimitSeconds && Time.time - startTime < seconds + 5) return;
                report += line;
                Require(fields.All(field => field.Deliveries == deliveries && field.LastMaxSpeed > .8f), "Each reader gets the map once: " + report);
                effect.Stop();
                UnityEngine.Object.Destroy(effect.gameObject);
                if (++round < rounds.Length)
                {
                    Play();
                    return;
                }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: Unity Flow Maps in many groups, after a lost read-back, and for a reader that comes back\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            LiberaFluidFieldReadback.LoseNext = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
