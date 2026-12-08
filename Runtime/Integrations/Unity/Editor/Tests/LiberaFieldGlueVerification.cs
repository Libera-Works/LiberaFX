using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// World Field glue in Unity (world-layers.md §8), same expectations as Unreal's Libera.Runtime.FieldGlue:
    /// a Gust effect (origin) publishes a box of wind blowing +Y with engine physics; a Pebble effect (x = 4)
    /// collects the sphere a Libera Field Source registers at (5, 0, 0); a Libera Field Receiver queries the wind.
    /// Fixtures: CommentImageSmokeTests --world-field-fixtures DIR (field-glue.txt); set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFieldGlueVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFieldGlueVerification
    {
        const string Key = "LiberaFieldGlueVerification.Active";
        static LiberaFxSpawnableComponent[] effects;
        static string pebbleSystem;
        static LiberaFxFieldSource hand;
        static LiberaFxFieldReceiver receiver;
        static int startFrame, stage;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "field-glue-verification.txt");

        static LiberaFieldGlueVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                var lines = File.ReadAllLines(Path.Combine(directory, "field-glue.txt"));
                Require(lines.Length == 2, "Two field glue fixtures.");
                var camera = new GameObject("Field glue camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(2, 0, -10);
                camera.tag = "MainCamera";
                effects = new LiberaFxSpawnableComponent[2];
                for (var i = 0; i < 2; ++i)
                {
                    var parts = lines[i].Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                    var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, parts[1])));
                    var owner = new GameObject(parts[0]);
                    owner.transform.position = new Vector3(i == 0 ? 0 : 4, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxSpawnableComponent>();
                    Require(effects[i].ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                        "Configure " + parts[0] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + parts[0] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + parts[0] + ": " + effects[i].LastError);
                    if (i == 1) pebbleSystem = parts[2];
                }
                // The Hand: a Field Source sphere of radius 0.5 at (5, 0, 0).
                var handObject = new GameObject("Hand");
                handObject.transform.position = new Vector3(5, 0, 0);
                hand = handObject.AddComponent<LiberaFxFieldSource>();
                hand.tags.Add("Libera.Hand.Left");
                hand.radius = .5f;
                // The Receiver reads the wind at x = 2 (1 outside the box: half push).
                var receiverObject = new GameObject("Receiver");
                receiverObject.transform.position = new Vector3(2, 0, 0);
                receiver = receiverObject.AddComponent<LiberaFxFieldReceiver>();
                receiver.tags.Add("Libera.Wind");
                startFrame = Time.frameCount;
                stage = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (stage == 0)
                {
                    if (Time.frameCount < startFrame + 6) return;
                    foreach (var effect in effects)
                        Require(effect.LastSimulationBatchSize == 2, "Both effects share one native frame: " + effect.LastSimulationBatchSize + " " + effect.LastError);
                    var wind = receiver.QueryAt(receiver.transform.position);
                    report += $"Wind at the Receiver: force {wind.force:F6} influence {wind.influence:F6} count {wind.count}\n";
                    Require(Near(wind.force.y, 1.5) && Near(wind.force.x, 0) && Near(wind.influence, .5) && wind.count == 1, "The Receiver reads the published wind: " + report);
                    Require(Near(receiver.QueryAt(new Vector3(.5f, 0, 0)).force.y, 3), "Inside the box the wind is full.");
                    Require(receiver.QueryAt(new Vector3(10, 0, 0)).count == 0, "Far away there is no wind.");
                    Require(LiberaFxSharedSimulation.LastPhysicsEventCount == 1, "One physics event: " + LiberaFxSharedSimulation.LastPhysicsEventCount);
                    var center = Color(1);
                    var next = Color(2);
                    report += $"Pebble at the Hand {center}, next to it {next}\n";
                    Require(Near(center.y, -.5) && Near(center.z, 1), "Inside the Hand: " + report);
                    Require(Near(next.y, .5) && Near(next.z, 0) && Near(next.w, 1), "Next to the Hand: " + report);
                    hand.enabled = false;
                    startFrame = Time.frameCount;
                    stage = 1;
                    return;
                }
                if (Time.frameCount < startFrame + 3) return;
                EditorApplication.update -= Check;
                var gone = Color(2);
                report += $"After removing the Hand {gone}\n";
                Require(Near(gone.z, 0) && Near(gone.w, 0), "The removed Hand is gone: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Field Source / Receiver, physics events and external shapes match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static Vector4 Color(ulong id)
        {
            var nodeId = new NativeSignal(pebbleSystem).Id;
            Require(effects[1].InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok, "Read CPU particle count.");
            for (var index = 0u; index < count; ++index)
                if (effects[1].InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok && particle.Id == id)
                    return new Vector4((float)particle.ColorR, (float)particle.ColorG, (float)particle.ColorB, (float)particle.ColorA);
            throw new InvalidOperationException("Pebble particle " + id + " is not alive.");
        }

        static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-4;
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
