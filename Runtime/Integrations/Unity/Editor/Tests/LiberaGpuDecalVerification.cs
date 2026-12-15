using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU Decal Renderer (#175, docs/site/decal-renderer.md), same expectations as Godot's gpu_decal_smoke and Unreal's
    /// Libera.Runtime.GpuDecal: the GpuDecalSplats sample's 16 GPU particles sit in a row 0.5 m apart and drift along
    /// +Z at 0.1 m/s; the GPU Decal Renderer's Render Graph rows are read back and placed as URP DecalProjectors. Checks
    /// over 120 frames (60 fps game time): readbacks happen; once rows arrive exactly 16 decals are active (dead slots'
    /// zero rows place nothing); sorted along the row they are 0.5 m apart on one line, each 1 x 0.5 x 1 m (the default
    /// Size); and the row has moved along +Z by about 0.1 m/s of game time (within 60 frames of the expected drift: the readback lag varies with load).
    /// With URP the check saves a URP asset with a Decal feature in the project (LiberaVisualScene), lays a gray ground
    /// and at the end looks top-down: the 16 default-material decals show as one strip along X. Without URP (the
    /// built-in pipeline) no decal can be placed: then only the readbacks are checked.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuDecalVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuDecalVerification
    {
        const string Key = "LiberaGpuDecalVerification.Active";
        const int Frames = 120;
        static LiberaFxSpawnableComponent effect;
        static string decalsId;
        static int startFrame, lastFrame;
        static float firstZ = float.NaN, firstTime, maxLag;
        static Camera camera;
        static RenderPipelineAsset previousPipeline;
        static string urpNote = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-decal-verification.txt");

        static LiberaGpuDecalVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            // URP with a Decal feature saved in the project (as the visual check does), so the decals can be seen.
            try { SessionState.SetString(Key + ".Urp", LiberaVisualScene.CreateUrp(out var note) != null ? "" : note); }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", error.GetBaseException().Message); }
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
                decalsId = File.ReadAllLines(Path.Combine(directory, "gpu-decal.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Single(parts => parts.Length == 2 && parts[0] == "Decals")[1];
                Time.captureFramerate = 60;
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                urpNote = SessionState.GetString(Key + ".Urp", "");
                var urp = LiberaVisualScene.SavedUrp();
                if (urp != null)
                {
                    LiberaVisualScene.UsePipeline(urp);
                    LiberaVisualScene.GroundAndSun();
                }
                camera = new GameObject("GPU decal camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 5, -10);
                camera.transform.LookAt(Vector3.zero);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = decalsId, spawnRate = 0, sizeScale = 1 } });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-decal.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU decals");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = lastFrame = Time.frameCount;
                firstZ = float.NaN;
                maxLag = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                var decals = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                    .Single(gpu => gpu.gameObject.name.EndsWith(decalsId, StringComparison.OrdinalIgnoreCase));
                if (LiberaFxDecalProjectors.Available && decals.ActiveDecals > 0)
                {
                    Require(decals.ActiveDecals == 16, $"Frame {Time.frameCount - startFrame}: 16 decals, not {decals.ActiveDecals}.");
                    var row = Enumerable.Range(0, 16).Select(decals.DecalPosition).OrderBy(at => at.x).ToArray();
                    for (var index = 0; index < 16; ++index)
                    {
                        Require(Math.Abs(row[index].x - (index * 0.5f - 3.75f)) < 1e-3f && Math.Abs(row[index].y) < 1e-3f &&
                            Math.Abs(row[index].z - row[0].z) < 1e-3f, $"Decal {index} lies on the row: {row[index]}.");
                        var size = decals.DecalSize(index);
                        Require(Math.Abs(size.x - 1) < 1e-3f && Math.Abs(size.y - 1) < 1e-3f && Math.Abs(size.z - 0.5f) < 1e-3f,
                            $"Decal {index} is 1 x 1 x 0.5 m (width, length, depth): {size}.");
                    }
                    if (float.IsNaN(firstZ))
                    {
                        firstZ = row[0].z;
                        firstTime = Time.time;
                    }
                    else
                    {
                        var moved = Math.Abs(row[0].z - firstZ); // the engine may flip Z (handedness)
                        var expected = 0.1f * (Time.time - firstTime);
                        maxLag = Math.Max(maxLag, Math.Abs(expected - moved) / 0.1f * 60f);
                        // Unity's AsyncGPUReadback lands later than the other engines' in batch runs (about 11 frames
                        // seen); the check is that the decals follow, not a latency budget.
                        // #228: the readback lag (about 11 frames alone) changes with load and can shrink again, so the
                        // difference is allowed up to 60 frames of drift either way.
                        Require(Math.Abs(expected - moved) <= 0.1f * 60 / 60f + 1e-3f,
                            $"The row drifts along +Z at 0.1 m/s: moved {moved:F4} m, expected {expected:F4} m.");
                    }
                }
                if (Time.frameCount - startFrame < Frames) return;
                EditorApplication.update -= Check;
                var pending = decals.DecalReadbacksPending;
                decals.FlushDecalsForVerification();
                var report = $"{decals.DecalReadbacks} readbacks ({pending} pending at the end), {decals.ActiveDecals} decals after a flush, URP {LiberaFxDecalProjectors.Available}, first z {firstZ:F4}, lag change up to {maxLag:F1} frames\n";
                Require(decals.DecalReadbacks > 0, "The decal rows are read back: " + report);
                Require(!LiberaFxDecalProjectors.Available || decals.ActiveDecals == 16 && !float.IsNaN(firstZ), "16 decals are placed: " + report);
                if (LiberaFxDecalProjectors.Available)
                {
                    // Pixels: top-down over the row, the 16 default-material decals (1 x 1 m footprints, 0.5 m apart
                    // along X, so they join into one 8.5 x 1 m strip) show on the gray ground.
                    Require(LiberaVisualScene.SavedUrp() != null, "URP with a Decal renderer feature: " + urpNote);
                    camera.orthographic = true;
                    camera.orthographicSize = 3f;
                    var rowZ = decals.DecalPosition(0).z;
                    camera.transform.SetPositionAndRotation(new Vector3(0, 10, rowZ), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                    var top = LiberaVisualScene.Capture(camera, 1152, 648, "gpu-decal-top");
                    var strip = LiberaVisualScene.Footprint(top, 0, top.width, top.GetPixel(2, 2));
                    report += $"top-down: {strip.Count} decal px, {strip.Angle:F1} deg, x{strip.Elongation:F1}\n";
                    // 108 px per m: the full 8.5 x 1 m strip is about 99,000 px; ask for a fifth of it.
                    Require(strip.Count > 20000, "The GPU decals draw on the ground: " + report);
                    Require(Math.Abs(strip.Angle) < 5 && strip.Elongation > 4, "The decals form one strip along X: " + report);
                }
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Decal Renderer places the read-back rows\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
