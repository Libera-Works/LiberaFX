using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Spray of a Fluid 3D's water (#399, docs/design/fluid-spray.md), same expectations as Godot's fluid_spray_smoke and Unreal's
    /// Libera.Runtime.FluidSpray: fluid-spray.lfxp pours water into a pool in a box of 2 m; the points that its surface throws spawn
    /// two GPU "Drops" each, which keep the place and the velocity of their birth. fluid-spray-still.lfxp is the same pool without
    /// the source: no point, from the first frame on. fluid-spray-full.lfxp has room for one drop: the statistics count the others.
    /// The water of fluid-spray-stop.lfxp is off on Low: it throws nothing then.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFluidSprayVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluidSprayVerification
    {
        const string Key = "LiberaFluidSprayVerification.Active";
        const int Capacity = 8192, PerPoint = 2, Frames = 150; // 2.5 s; the jet meets the pool after about 35 frames
        const float FromSpeed = 1.25f;
        // The jet leaves its source at 1.6 m and meets the pool, 0.6 m deep, around the box's middle.
        const float Highest = 0.85f, Widest = 0.4f;
        static readonly string[] Names = { "fluid-spray-still", "fluid-spray", "fluid-spray-full", "fluid-spray-stop" };
        static readonly LiberaFxEffect[] effects = new LiberaFxEffect[4];
        // The tier and the frames of each part of the last effect: on, off and on again.
        static readonly (int tier, int frames)[] Parts = { (2, 90), (0, 30), (2, 90) };
        static readonly List<uint> thrown = new List<uint>();
        static int startFrame, previousTier;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-spray-verification.txt");

        static LiberaFluidSprayVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                Time.captureFramerate = 60;
                var camera = new GameObject("Fluid spray camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(1, 1, -5);
                camera.tag = "MainCamera";
                previousTier = LiberaFxQuality.Tier;
                for (var i = 0; i < 3; ++i) Play(directory, i);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Play(string directory, int i)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp")));
            var owner = new GameObject(Names[i]);
            owner.SetActive(false);
            effects[i] = owner.AddComponent<LiberaFxEffect>();
            Require(effects[i].ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                "Configure " + Names[i] + ": " + effects[i].LastError);
            owner.SetActive(true);
            Require(effects[i].Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effects[i].LastError);
        }

        static void Check()
        {
            try
            {
                var part = thrown.Count;
                if (Time.frameCount - startFrame < (effects[3] ? Parts[part].frames : Frames)) return;
                startFrame = Time.frameCount;
                if (!effects[3])
                {
                    report = Verify();
                    LiberaFxQuality.Tier = Parts[0].tier;
                    Play(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES"), 3);
                    return;
                }
                Read(3, out var state, out _);
                thrown.Add(state[8]);
                if (++part < Parts.Length)
                {
                    LiberaFxQuality.Tier = Parts[part].tier;
                    return;
                }
                EditorApplication.update -= Check;
                report += "points while on, off and on again: " + string.Join(", ", thrown) + "\n";
                Require(thrown[0] > 20 && thrown[1] == thrown[0] && thrown[2] > thrown[1], "Water that is off throws no spray: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity makes spray from the water of a Fluid 3D\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static string Verify()
        {
            var report = Read(0, out var still, out var none);
            Require(still[4] > 0 && still[8] == 0 && none.Length == 0, "Still water throws nothing: " + report);
            report += Read(1, out var pour, out var drops);
            Require(pour[8] > 20 && pour[3] == pour[8] * PerPoint && pour[5] == 0, "Every point spawns two drops, none dropped: " + report);
            Require(drops.Length == pour[3], "Every drop lives: " + report);
            var box = new Bounds(Vector3.one, Vector3.one * (2 + 2e-4f));
            var places = new HashSet<Vector3>();
            foreach (var drop in drops)
            {
                var at = drop.Position;
                places.Add(at);
                Require(box.Contains(at), "Drops start in the box, not at " + at + ": " + report);
                Require(drop.Velocity.magnitude >= FromSpeed, "Drops start faster than From speed: " + report);
                Require(at.y <= Highest && new Vector2(at.x - 1, at.z - 1).magnitude <= Widest,
                    "Drops start where the jet hits the pool, not at " + at + ": " + report);
                Require(drop.Velocity.y > 0, "Drops are thrown up: " + report);
            }
            Require(places.Count == pour[8], "Every point is at a place of its own: " + places.Count + ", " + report);
            Require(Counted(0) == 0 && Counted(1) == 0, "With room for all, the statistics count nothing: " + report);
            report += Read(2, out var full, out _);
            var counted = Counted(2);
            Require(full[5] > 20 && counted > 0 && counted <= full[5], "The statistics count the drops that had no room: " + counted + ", " + report);
            return report + "counted " + counted + "\n";
        }

        static ulong Counted(int index) => effects[index].Statistics.Counters.Single(counter => counter.Id == "gpuEventSpawns").Value;

        static string Read(int index, out uint[] state, out LiberaGpuParticle[] alive)
        {
            Require(string.IsNullOrEmpty(effects[index].LastError), Names[index] + ": " + effects[index].LastError);
            var systems = effects[index].GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(systems.Length == 1 && systems[0].Capacity == (index == 2 ? 1 : Capacity) && systems[0].HasEventSpawn, Names[index] + " runs one GPU system, Drops.");
            state = systems[0].ReadSpawnStateForTest();
            var particles = new LiberaGpuParticle[systems[0].Capacity];
            systems[0].ReadbackForDiagnostics(particles);
            alive = particles.Where(particle => particle.Alive).ToArray();
            return $"{Names[index]}: points {state[8]}, births {state[3]}, takes {state[4]}, dropped {state[5]}, alive {alive.Length}\n";
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            LiberaFxQuality.Tier = previousTier;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
