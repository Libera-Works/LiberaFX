using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #566: what is built once for every camera follows the effect's camera (docs/site/render-graph.md, "Camera used for Render
    /// View"): Effect Camera Override, else the game camera on the main screen, with or without the MainCamera tag, else a camera that draws
    /// into a texture. A CPU decal, a GPU decal and a CPU metaball surface under the Distortion slot have a size only for a camera at X of at
    /// least 0. In play mode with real frames; the effects play on while the cameras change. Scene Depth:
    /// LiberaSceneDepthVerification.RunCapture. Fixtures: LIBERAFX_DRAW_ORDER_FIXTURES. Needs URP. Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEffectCameraVerification
    {
        const string Key = "LiberaEffectCameraVerification.Active";
        const int Turn = 12;
        enum Use { Off, Screen, Texture, Override }
        // The two cameras: where, how used, and whether tagged MainCamera. Shown: the effects have a size.
        static readonly (string Name, float X, Use Use, bool Tag, float OtherX, Use Other, bool OtherTag, bool Shown)[] cases =
        {
            ("a tagged camera at -3", -3, Use.Screen, true, 0, Use.Off, false, false),
            ("a tagged camera at 3", 3, Use.Screen, true, 0, Use.Off, false, true),
            ("a camera without a tag at -3", -3, Use.Screen, false, 0, Use.Off, false, false),
            ("a camera without a tag at 3", 3, Use.Screen, false, 0, Use.Off, false, true),
            ("the override at 3 beside a tagged camera", -3, Use.Screen, true, 3, Use.Override, false, true),
            ("the override at -3 beside a tagged camera", 3, Use.Screen, true, -3, Use.Override, false, false),
            ("only a camera into a texture at -3", -3, Use.Texture, false, 0, Use.Off, false, false),
            ("a tagged camera into a texture beside the screen's at 3", 3, Use.Screen, false, -3, Use.Texture, true, true),
            // The game may render a camera that is off by hand: the last one stays.
            ("the last camera, now off, at -3", -3, Use.Off, true, 0, Use.Off, false, false),
            ("the last camera, now off, at 3", 3, Use.Off, true, 0, Use.Off, false, true)
        };
        static readonly string[] files = { "per-view-decal.lfxp", "per-view-gpu-decal.lfxp", "per-view-slot-metaball.lfxp" };
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly List<string> failures = new List<string>();
        static readonly Camera[] cameras = new Camera[2];
        static RenderTexture target;
        static int at, startFrame;

        static LiberaEffectCameraVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Require(LiberaFxDecalProjectors.Available, "This project has no URP DecalProjector: stage it with the Universal package.");
                Time.captureFramerate = 60;
                target = new RenderTexture(160, 120, 24, RenderTextureFormat.ARGB32);
                for (var index = 0; index < 2; ++index) cameras[index] = new GameObject("Effect camera " + index).AddComponent<Camera>();
                cameras[1].depth = 10; // drawn after the other one
                at = 0;
                Place();
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
                foreach (var file in files)
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, file));
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject(file);
                    owner.SetActive(false);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, LiberaPerViewVerification.GpuBindings(bytes)) == NativeResult.Ok, file + ": " + effect.LastError);
                    effect.SkipUnseenDraws = false;
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, file + " does not play: " + effect.LastError);
                    effects.Add(effect);
                }
                Place();
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Place()
        {
            var turn = cases[at];
            Set(0, turn.X, turn.Use, turn.Tag);
            Set(1, turn.OtherX, turn.Other, turn.OtherTag);
            startFrame = Time.frameCount;
        }

        static void Set(int index, float x, Use use, bool tag)
        {
            var camera = cameras[index];
            camera.enabled = use == Use.Screen || use == Use.Texture;
            camera.targetTexture = use == Use.Texture ? target : null;
            camera.tag = tag ? "MainCamera" : "Untagged";
            camera.transform.position = new Vector3(x, 4, -6);
            camera.transform.LookAt(Vector3.zero);
            if (index == 1)
                foreach (var effect in effects) effect.EffectCameraOverride = use == Use.Override ? camera : null;
        }

        static void Step()
        {
            try
            {
                if (Time.frameCount < startFrame + Turn) return;
                // A GPU decal is placed from a readback, some frames late.
                foreach (var gpu in effects[1].GetComponentsInChildren<LiberaGpuParticleRuntime>()) gpu.FlushDecalsForVerification();
                for (var index = 0; index < files.Length; ++index)
                {
                    var shown = Shown(index);
                    Debug.Log($"OBS effect camera, {cases[at].Name}, {files[index]}: {shown}");
                    if (shown != cases[at].Shown) failures.Add($"{files[index]} with {cases[at].Name}: shown {shown}, expected {cases[at].Shown}");
                    if (!string.IsNullOrEmpty(effects[index].LastError)) failures.Add(files[index] + ": " + effects[index].LastError);
                }
                if (++at < cases.Length) Place();
                else Finish(failures.Count == 0 ? null : new InvalidOperationException(string.Join("\n", failures)));
            }
            catch (Exception error) { Finish(error); }
        }

        static bool Shown(int index)
        {
            if (files[index].Contains("decal"))
                return effects[index].GetComponentsInChildren<Transform>().Any(item => item.name.StartsWith("Libera FX decal", StringComparison.Ordinal));
            var surfaces = Resources.FindObjectsOfTypeAll<Mesh>().Where(mesh => mesh.name.StartsWith("Libera FX metaball surface", StringComparison.Ordinal)).ToArray();
            Require(surfaces.Length == 1, "The metaball card under a slot has one surface, not " + surfaces.Length);
            return surfaces[0].subMeshCount > 0 && surfaces[0].GetSubMesh(0).indexCount > 0;
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            if (error != null) Debug.LogError("Effect camera FAILED: " + error);
            else Debug.Log("PASS: decals and slots follow the effect's camera");
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
