using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #193 One effect hangs the chain of every lamp in the scene, same expectations as Unreal's Libera.Runtime.SharedChains
    /// and Godot's shared_chains_smoke. Three objects publish their chain (Libera Point Source, attribute InvMass) under one
    /// shared name; particles show where the effect's Constrain Points put the points. A lamp moves: its hook follows. A lamp
    /// is destroyed: its points read Alive 0 (size 0) during the grace, then they are gone; the other chains hang on.
    /// Fixtures: LiberaFx.Tests --shared-chains-fixtures DIR; set LIBERAFX_UNITY_SHARED_CHAINS_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaSharedChainsVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSharedChainsVerification
    {
        const string Key = "LiberaSharedChainsVerification.Active";
        sealed class Lamp { public string name; public Vector3 hook; public GameObject owner; public float lowest; }

        static LiberaFxSpawnableComponent effect;
        static readonly List<Lamp> lamps = new List<Lamp>();
        // The lamps with a particle at their hook, with particles of full size, and with particles of size 0.
        static readonly HashSet<string> hooks = new HashSet<string>(), present = new HashSet<string>(), gone = new HashSet<string>();
        static string system, sharedName, moved, removed;
        static Vector3 move;
        static int points, startFrame, step;
        static float spacing, size, tolerance;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "shared-chains-verification.txt");

        static LiberaSharedChainsVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static float F(string text) => float.Parse(text, CultureInfo.InvariantCulture);

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SHARED_CHAINS_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SHARED_CHAINS_FIXTURES.");
                foreach (var line in File.ReadAllLines(Path.Combine(directory, "shared-chains.txt")))
                {
                    var w = line.Trim().Split(' ');
                    switch (w[0])
                    {
                        case "system": system = w[1]; break;
                        case "name": sharedName = w[1]; break;
                        case "points": points = int.Parse(w[1], CultureInfo.InvariantCulture); break;
                        case "spacing": spacing = F(w[1]); break;
                        case "size": size = F(w[1]); break;
                        case "tolerance": tolerance = F(w[1]); break;
                        case "remove": removed = w[1]; break;
                        case "move": moved = w[1]; move = new Vector3(F(w[2]), F(w[3]), F(w[4])); break;
                        case "lamp": lamps.Add(new Lamp { name = w[1], hook = new Vector3(F(w[2]), F(w[3]), F(w[4])) }); break;
                    }
                }
                Require(system != null && sharedName != null && moved != null && removed != null && lamps.Count == 3 && points > 1,
                    "shared-chains.txt is complete.");
                Time.captureFramerate = 60; // fixed 60 fps game time: batchmode frames are far shorter
                var camera = new GameObject("Shared chains camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 2, -10);
                camera.tag = "MainCamera";
                foreach (var lamp in lamps)
                {
                    lamp.owner = new GameObject("Lamp " + lamp.name);
                    lamp.owner.transform.position = lamp.hook;
                    var source = lamp.owner.AddComponent<LiberaFxPointSource>();
                    source.localPoints = Enumerable.Range(0, points).Select(point => new Vector3(point * spacing, 0, 0)).ToList();
                    source.SetPointAttribute("InvMass", Enumerable.Range(0, points).Select(point => new Vector4(point == 0 ? 0 : 1, 0, 0, 0)));
                    source.sharedName = sharedName;
                }
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "shared-chains.lfxp")));
                var owner = new GameObject("Every lamp's chain");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // Every particle is within reach of one lamp's hook. Unity axes and metres are the effect's (default basis).
        static void Read(bool strict)
        {
            hooks.Clear();
            present.Clear();
            gone.Clear();
            var reach = (points - 1) * spacing * 1.1f;
            var id = new NativeSignal(system).Id;
            Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok, "Read the particle count.");
            for (uint index = 0; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a particle.");
                var at = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
                var lamp = lamps.FirstOrDefault(item => Vector3.Distance(at, item.hook) < reach);
                if (lamp == null)
                {
                    // A place no point holds (before the lamps publish, after a lamp's grace) reads the origin and Alive 0.
                    var free = at.magnitude < 1e-6f && particle.SizeX < 1e-6;
                    Require(!strict || free,
                        $"The point at {at:F4} (size {particle.SizeX}) hangs from no hook, {Time.frameCount - startFrame} frames into step {step}.");
                    continue;
                }
                (Mathf.Abs((float)particle.SizeX - size) < 1e-5f ? present : gone).Add(lamp.name);
                if (Vector3.Distance(at, lamp.hook) < tolerance) hooks.Add(lamp.name);
                lamp.lowest = Mathf.Max(lamp.lowest, lamp.hook.y - at.y);
            }
        }

        static void Check()
        {
            try
            {
                var frame = Time.frameCount - startFrame;
                Read(step != 1 || frame >= 30); // the particles of the old hook live on for a moment after the lamp moved
                switch (step)
                {
                    case 0 when frame >= 60:
                    {
                        foreach (var lamp in lamps)
                        {
                            report += $"lamp {lamp.name} hung {lamp.lowest:F3} m below its hook\n";
                            Require(hooks.Contains(lamp.name), $"Lamp {lamp.name}: the hook stays.");
                            Require(lamp.lowest > .5f * (points - 1) * spacing, $"Lamp {lamp.name}: the chain falls from it.");
                        }
                        var mover = lamps.Single(lamp => lamp.name == moved);
                        mover.hook += move;
                        mover.owner.transform.position = mover.hook;
                        UnityEngine.Object.Destroy(lamps.Single(lamp => lamp.name == removed).owner);
                        startFrame = Time.frameCount;
                        step = 1;
                        break;
                    }
                    case 1 when frame >= 30:
                        Require(hooks.Contains(moved), "The hook follows its lamp.");
                        Require(gone.SetEquals(new[] { removed }),
                            "The points of the lamp that went read Alive 0 (size 0) during the grace: " + string.Join(", ", gone));
                        Require(present.Count == 2 && !present.Contains(removed), "The others hang on.");
                        startFrame = Time.frameCount;
                        step = 2;
                        break;
                    case 2 when frame >= 150:
                        Require(gone.Count == 0 && present.Count == 2 && !present.Contains(removed), "After the grace they are gone.");
                        EditorApplication.update -= Check;
                        File.WriteAllText(ResultPath, report + "PASS: Unity shared chains: one effect hangs every lamp's chain\n");
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            if (error != null)
            {
                Debug.LogError("Shared chains FAILED: " + error + "\n" + report);
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
