using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #307 split screen (play mode, two enabled cameras with half-screen viewports, no manual Render): the work is counted
    /// per camera instead of timed. Six fountains of about 1,000 CPU particles run one GPU chain per frame with one camera and
    /// two with two cameras (one batch per camera; before #307 a second camera turned batching off: 12 chains), and the
    /// bytes read back per chain do not grow with the particles (before #307 every instance was read back: 64 bytes per
    /// particle, a committed D3D12 resource each time). #303: the particles are read from the simulation once for both
    /// cameras. The picture equals the one with batching off. One effect only one
    /// of the cameras sees is built every frame, whichever camera it is. Fixtures: LIBERAFX_SPLIT_SCREEN_FIXTURES = the
    /// regen-fixtures.py root. Run LiberaFx.Unity.Editor.LiberaSplitScreenVerification.Run (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSplitScreenVerification
    {
        const string Key = "LiberaSplitScreenVerification.Active";
        const int Width = 640, Height = 180, Effects = 6, Frames = 12;
        static readonly List<string> failures = new List<string>();
        static readonly List<GameObject> effects = new List<GameObject>();
        static readonly Camera[] cameras = new Camera[2];
        static RenderTexture target;
        static Color32[] batched;
        static int frame;
        static long chains, bytes, particles, oneCamera;

        static LiberaSplitScreenVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
                Time.captureFramerate = 60;
                LiberaFxCpuSpriteBatches.Enabled = true;
                target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                for (var index = 0; index < 2; ++index)
                {
                    var camera = cameras[index] = new GameObject("Split screen camera " + index).AddComponent<Camera>();
                    camera.targetTexture = target;
                    camera.clearFlags = CameraClearFlags.SolidColor;
                    camera.backgroundColor = Color.black;
                    camera.transform.position = new Vector3(index == 0 ? -4 : 4, 4, -12);
                    camera.transform.LookAt(new Vector3(0, 1, 0));
                }
                cameras[0].tag = "MainCamera";
                cameras[1].enabled = false;
                for (var index = 0; index < Effects; ++index) Add(new Vector3((index - 2.5f) * 1.5f, 0, index % 2));
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Add(Vector3 position)
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_SPLIT_SCREEN_FIXTURES");
            Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Set LIBERAFX_SPLIT_SCREEN_FIXTURES.");
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(root, "comparison", "engine-fountain-sim-1k.lfxp")));
            var owner = new GameObject("Split screen effect");
            owner.transform.position = position;
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, null) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            effects.Add(owner);
        }

        static void Split()
        {
            cameras[1].enabled = true;
            cameras[0].rect = new Rect(0, 0, .5f, 1);
            cameras[1].rect = new Rect(.5f, 0, .5f, 1);
        }

        static void StartCount()
        {
            // At most two read-backs are in flight per chain: on a busy GPU none would start while these are pending.
            UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests();
            chains = LiberaFxCpuSpriteGpu.Chains;
            bytes = LiberaFxCpuSpriteGpu.ReadBackBytes;
            particles = LiberaFxCpuParticleRenderInstance.ParticleReads;
        }

        // The chains since StartCount are expected per frame, and a chain reads back a few bytes at most.
        static void EndCount(string what, int expected)
        {
            var run = LiberaFxCpuSpriteGpu.Chains - chains;
            var read = LiberaFxCpuSpriteGpu.ReadBackBytes - bytes;
            particles = LiberaFxCpuParticleRenderInstance.ParticleReads - particles;
            Debug.Log("OBS split screen " + what + ": " + run + " chains, " + read + " bytes read back and " + particles + " particles read in " + Frames + " frames");
            Check(run == expected * Frames, what + ": " + expected + " GPU chain(s) per frame, not " + run / (double)Frames);
            Check(read > 0 && read <= 16 * run, what + ": a chain reads back its reach only (" + read + " bytes by " + run + " chains)");
        }

        static void Step()
        {
            try
            {
                switch (++frame)
                {
                    case 70: StartCount(); break;
                    case 70 + Frames: EndCount("one camera", 1); oneCamera = particles; Split(); break;
                    case 90: StartCount(); break;
                    case 90 + Frames:
                        EndCount("two cameras", 2);
                        // The fountains still grow: about 1.3 times the particles of the 20 frames earlier (2.5 times when read twice).
                        Check(oneCamera > 100 * Effects * Frames && particles < oneCamera * 3 / 2,
                            "#303: a second camera reads no particle again: " + particles + " read, " + oneCamera + " with one camera");
                        LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                        Check(batches == 2 && members == 2 * Effects, "one batch per camera holds every effect: " + batches + " batches, " + members + " members");
                        Time.timeScale = 0; // the next frames draw the same particles
                        break;
                    case 106:
                        batched = Capture("batched");
                        LiberaFxCpuSpriteBatches.Enabled = false;
                        break;
                    case 110:
                        LiberaFxCpuSpriteBatches.Counts(out batches, out _);
                        Check(batches == 0, "batching off leaves no batch (" + batches + ")");
                        Compare(batched, Capture("alone"));
                        LiberaFxCpuSpriteBatches.Enabled = true;
                        Time.timeScale = 1;
                        foreach (var effect in effects) Object.Destroy(effect);
                        effects.Clear();
                        Add(Vector3.zero);
                        break;
                    case 170: cameras[0].transform.Rotate(0, 180, 0, Space.World); break;
                    case 180: StartCount(); break;
                    case 180 + Frames:
                        EndCount("only the second camera sees the effect", 2);
                        cameras[0].transform.Rotate(0, 180, 0, Space.World);
                        cameras[1].transform.Rotate(0, 180, 0, Space.World);
                        break;
                    case 202: StartCount(); break;
                    case 202 + Frames:
                        EndCount("only the first camera sees the effect", 2);
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        // What the player loop's cameras drew this frame.
        static Color32[] Capture(string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            LiberaTestCapture.Save(image, name);
            var pixels = image.GetPixels32();
            Object.DestroyImmediate(image);
            return pixels;
        }

        static void Compare(Color32[] on, Color32[] off)
        {
            int differing = 0, left = 0, right = 0, worst = 0;
            for (var index = 0; index < on.Length; ++index)
            {
                var d = Math.Max(Math.Abs(on[index].r - off[index].r), Math.Max(Math.Abs(on[index].g - off[index].g), Math.Abs(on[index].b - off[index].b)));
                worst = Math.Max(worst, d);
                if (d > 3) ++differing;
                if (off[index].r + off[index].g + off[index].b <= 90) continue;
                if (index % Width < Width / 2) ++left; else ++right;
            }
            Debug.Log("OBS split screen picture: differing " + differing + " of " + on.Length + ", worst " + worst + ", lit left " + left + " right " + right);
            Check(left > 100 && right > 100, "both halves show the effects (" + left + ", " + right + " lit pixels)");
            Check(differing * 1000 <= on.Length, "batched and alone draw the same picture (" + differing + " pixels differ, worst " + worst + ")");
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
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (error != null) Debug.LogError("Split screen FAILED: " + error);
            else Debug.Log("PASS: split screen draws CPU particles in one batch per camera");
            EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
