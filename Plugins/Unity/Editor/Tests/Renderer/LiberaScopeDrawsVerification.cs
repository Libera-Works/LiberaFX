using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #369 scope-draws.lfxp (--effect-node-fixtures, Tests/ScopeDrawsFixture.cs): every renderer inside a Spawnable Group, as
    /// Godot's scope_draws_smoke and Unreal's Libera.Runtime.ScopeDraws. The game's Signal "place" spawns two instances at once,
    /// 3 m left and right of the owner. Seen straight from above, over a black ground that receives the decals, an instance is two
    /// columns (CPU and GPU; the GPU ones in a group of their own) of 2 m cells: sprite, model, ribbon, decal, metaball and an
    /// Effect node. Checks: every cell of both instances is drawn; Stop with both running leaves nothing; a second play gives the
    /// same picture. Set LIBERAFX_EFFECT_NODE_FIXTURES; needs URP (LiberaVisualScene). Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaScopeDrawsVerification
    {
        const string Key = "LiberaScopeDrawsVerification.Active";
        const int Size = 640;
        const float Metres = 13;
        static readonly string[] Rows = { "sprite", "model", "ribbon", "decal", "metaball", "effect node" };
        static LiberaFxEffect effect;
        static Camera camera;
        static RenderPipelineAsset previousPipeline;
        static int phase, phaseFrame;
        static Dictionary<string, float> first;
        static readonly Dictionary<string, Vector3> centres = new(); // of the cells, in pixels

        static LiberaScopeDrawsVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            try
            {
                Require(LiberaVisualScene.CreateUrp(out var note) != null, "URP with a Decal renderer feature: " + note);
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error)
            {
                Debug.LogError("Scope draws FAILED: " + error);
                EditorApplication.Exit(1);
            }
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_EFFECT_NODE_FIXTURES.");
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                LiberaVisualScene.UsePipeline(LiberaVisualScene.SavedUrp());
                LiberaVisualScene.GroundAndSun();
                camera = new GameObject("Scope draws camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                camera.aspect = 1;
                camera.orthographic = true;
                camera.orthographicSize = Metres / 2;
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "scope-draws.lfxp")));
                // One program binding for each GPU Particle, in groups too (scope-draws.nodes.txt, "Gpu <id>").
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, File.ReadAllLines(Path.Combine(directory, "scope-draws.nodes.txt"))
                        .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2 && parts[0] == "Gpu")
                        .Select(parts => new LiberaFxUnityGpuProgramBinding { nodeId = parts[1], spawnRate = 0, sizeScale = 1 }).ToArray());
                var owner = new GameObject("Scope draws");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
                Play();
                foreach (var (place, left) in new[] { ("left", -3.0), ("right", 3.0) })
                    foreach (var (side, column) in new[] { ("CPU", -1.0), ("GPU", 1.0) })
                        for (var row = 0; row < Rows.Length; ++row)
                            centres[$"{place} {side} {Rows[row]}"] = camera.WorldToViewportPoint(World(left + column, 5 - 2 * row)) * Size;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Play()
        {
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            foreach (var x in new[] { -3.0, 3.0 })
                Require(effect.SendSignal("place", World(x, 0)) == NativeResult.Ok, "The Signal spawns an instance: " + effect.LastError);
            phaseFrame = Time.frameCount;
        }

        static void Check()
        {
            try
            {
                // GPU decals come from rows that are read back a few frames later.
                if (Time.frameCount < phaseFrame + (phase == 1 ? 3 : 30)) return;
                var cells = Cells(LiberaVisualScene.Capture(camera, Size, Size, phase == 1 ? "stopped" : phase == 0 ? "scope-draws" : "scope-draws-again"));
                Debug.Log($"SCOPE DRAWS phase {phase}: " + string.Join(", ", cells.Select(cell => $"{cell.Key} {cell.Value:F3}")));
                foreach (var (name, part) in cells.Select(cell => (cell.Key, cell.Value)))
                {
                    if (phase == 0) Require(part > .04f, $"{name} is drawn ({part:F3} of its cell).");
                    else if (phase == 1) Require(part == 0, $"Nothing of {name} is left after Stop ({part:F3}).");
                    else Require(Math.Abs(part - first[name]) < .02f, $"{name} looks the same when it is played again ({first[name]:F3}, {part:F3}).");
                }
                if (phase == 0)
                {
                    // #378: ribbons of the same Size are equally wide; the GPU one was twice as wide.
                    foreach (var place in new[] { "left", "right" })
                        Require(Math.Abs(cells[place + " GPU ribbon"] - cells[place + " CPU ribbon"]) < .03f,
                            $"The {place} GPU ribbon is as wide as the CPU ribbon ({cells[place + " GPU ribbon"]:F3}, {cells[place + " CPU ribbon"]:F3}).");
                    first = cells;
                    Require(effect.Stop() == NativeResult.Ok, "Stop with both instances running: " + effect.LastError);
                    phaseFrame = Time.frameCount;
                }
                else if (phase == 1) Play();
                else
                {
                    Finish(null);
                    return;
                }
                ++phase;
            }
            catch (Exception error) { Finish(error); }
        }

        // The part of each cell's middle 1.6 m that is not black.
        static Dictionary<string, float> Cells(Texture2D image)
        {
            var result = new Dictionary<string, float>();
            var half = (int)(.8f * Size / Metres);
            foreach (var (name, at) in centres.Select(centre => (centre.Key, centre.Value)))
            {
                var lit = 0;
                for (var y = (int)at.y - half; y < (int)at.y + half; ++y)
                    for (var x = (int)at.x - half; x < (int)at.x + half; ++x)
                        if (image.GetPixel(Mathf.Clamp(x, 0, Size - 1), Mathf.Clamp(y, 0, Size - 1)).maxColorComponent > .1f) ++lit;
                result[name] = lit / (4f * half * half);
            }
            Object.DestroyImmediate(image);
            return result;
        }

        static Vector3 World(double x, double z)
        {
            Require(effect.ConvertEffectToWorld(SpatialValueKind.Position, new[] { x, 0, z }, out var world) == NativeResult.Ok, "Effect to world: " + effect.LastError);
            return new Vector3((float)world[0], (float)world[1], (float)world[2]);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null) Debug.LogError("Scope draws FAILED: " + error);
            else Debug.Log("PASS: Unity draws every renderer inside a Spawnable Group, two instances at once");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
