using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #163 The reference effects (Effect Graph only) play in Unity, same expectations as Unreal's
    /// Libera.Runtime.ReferenceEffects and Godot's reference_effects_smoke: each package plays, no runtime error is
    /// reported, CPU particles appear within the first second, and a looping effect (byte 28 = 0: no auto-end when idle)
    /// has not finished after it. Nothing is bound (an empty binding asset): the ribbons (Trail, Beam) draw with the
    /// shipped default ribbon material, as in Unreal (#211) and Godot.
    /// #422: before that, the Trail starts without a camera: its sprites and its time run, and the ribbon, which faces the
    /// camera, is drawn as soon as there is one.
    /// Fixtures: LiberaFx.Tests --particle-sample-fixtures DIR; set
    /// LIBERAFX_UNITY_REFERENCE_FIXTURES=DIR. Run LiberaFx.Unity.Editor.LiberaReferenceEffectsVerification.Run in a
    /// dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaReferenceEffectsVerification
    {
        const string Key = "LiberaReferenceEffectsVerification.Active";
        static string[] packages;
        static int index = -1;
        static LiberaFxEffect effect;
        static bool looping;
        static ulong peak;
        static string error;
        static float started;
        static Camera camera;
        static int cameraPhase; // 0: no camera yet, 1: with a camera, 2: the camera is gone, 3: done
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "reference-effects-verification.txt");

        static LiberaReferenceEffectsVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_REFERENCE_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_REFERENCE_FIXTURES.");
                packages = Directory.GetFiles(directory, "Reference*.lfxp").Concat(new[] { "SimpleFlame", "CandleFlame", "FlameInWind", "GpuRibbonSleeve", "SparkPortal" }.Select(name => Path.Combine(directory, name + ".lfxp")))
                    .OrderBy(path => path, StringComparer.Ordinal).ToArray();
                Require(packages.Length >= 14, $"Expected the 14 reference packages, found {packages.Length}.");
                foreach (var other in Camera.allCameras) other.enabled = false;
                camera = new GameObject("Reference camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 2, -12);
                camera.tag = "MainCamera";
                camera.enabled = false;
                cameraPhase = 0;
                Time.captureDeltaTime = 1f / 60f; // fixed steps: each effect plays the same 60 frames on a busy machine
                Require(Camera.main == null && Camera.allCamerasCount == 0, "The test starts without a camera.");
                Start(packages.Single(path => Path.GetFileName(path) == "ReferenceTrail.lfxp"));
                EditorApplication.update += Check;
            }
            catch (Exception failure) { Finish(failure); }
        }

        static void Next()
        {
            if (effect != null) { effect.Stop(); UnityEngine.Object.Destroy(effect.gameObject); effect = null; }
            if (++index < packages.Length) Start(packages[index]);
        }

        static void Start(string path)
        {
            var bytes = File.ReadAllBytes(path);
            looping = bytes[28] == 0;
            peak = 0;
            error = null;
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(Path.GetFileNameWithoutExtension(path));
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            effect.Error += (result, message) => error ??= $"{result}: {message}";
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                owner.name + " configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, owner.name + " play: " + effect.LastError);
            started = Time.time;
        }

        // #422. Half a second per phase; a ribbon without a strip is listed as off.
        static void CheckCamera()
        {
            if (Time.time - started < .5f) return;
            var hasCamera = cameraPhase == 1;
            var ribbon = effect.InspectDrawVisibility().Single(entry => entry.kind == "cpuRibbon").state;
            var sprites = effect.Statistics?.CpuParticles ?? 0;
            report += $"Trail, camera {hasCamera} (phase {cameraPhase}): ribbon {ribbon}, CPU particles {sprites}\n";
            Require(effect.State == LiberaFxEffectState.Playing && sprites > 0, "The Trail plays with or without a camera.\n" + report);
            Require(ribbon != LiberaFxDrawVisibility.State.Off == hasCamera, "The ribbon has a strip only with a camera.\n" + report);
            var strips = Resources.FindObjectsOfTypeAll<Mesh>().Any(mesh => mesh.name == "Ribbon" && mesh.vertexCount > 0);
            Require(cameraPhase == 2 || strips == hasCamera, "The ribbon's mesh has vertices only with a camera.\n" + report);
            started = Time.time;
            camera.enabled = ++cameraPhase != 2;
            if (cameraPhase == 3) Next();
        }

        // The effect advances with the frame time; each effect gets one second of game time, whatever the clock says.
        static void Check()
        {
            try
            {
                var name = effect.gameObject.name;
                peak = Math.Max(peak, effect.Statistics?.CpuParticles ?? 0);
                Require(error == null, name + " reports no runtime error: " + error);
                if (cameraPhase < 3) { CheckCamera(); return; }
                if (Time.time - started < 1f) return;
                report += $"{name}: peak CPU particles {peak}, looping {looping}, finished {effect.State == LiberaFxEffectState.Finished}\n";
                Require(peak > 0, name + " makes CPU particles in its first second.\n" + report);
                Require(!looping || effect.State != LiberaFxEffectState.Finished, name + " (looping) is still playing after 1 s.\n" + report);
                Next();
                if (index < packages.Length) return;
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + $"PASS: Unity plays the {packages.Length} reference effects\n");
                Finish(null);
            }
            catch (Exception failure) { EditorApplication.update -= Check; Finish(failure); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception failure)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (failure != null) File.WriteAllText(ResultPath, "FAIL: " + failure + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(failure == null ? 0 : 1);
        }
    }
}
