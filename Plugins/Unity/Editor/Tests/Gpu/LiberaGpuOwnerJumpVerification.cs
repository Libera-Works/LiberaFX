using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #404 Owner Discontinuity (#128) in a GPU particle, same expectations as Godot's gpu_owner_jump_smoke: the particle keeps
    /// Color = (jumps so far, Kind, Distance, 1), Velocity = Offset and Position = the point (1, 2, 3) moved by the Delta Matrix.
    /// The expected values are worked out here from the two transforms; Unity's axes are the effect's. Inside an effect every position
    /// counts from where the owner stood when it began (docs/site/large-worlds.md), so the Delta Matrix moves such a point.
    /// A jump comes from ReportOwnerDiscontinuity, from ReportOwnerJump and from a new parent; an ordinary move is none.
    /// Fixtures: LiberaFx.Tests --emitter-delta-fixtures DIR; set LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuOwnerJumpVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuOwnerJumpVerification
    {
        const string Key = "LiberaGpuOwnerJumpVerification.Active";
        const int FramesPerStep = 5;
        static LiberaFxEffect effect;
        static Transform holder;
        static int step, stepFrame, jumps, kind;
        static Matrix4x4 from, to;
        static Vector3 begin; // the owner's place when the effect began
        static bool nextIsNow; // the new transform is the owner's own
        static string label, report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-owner-jump-verification.txt");

        static LiberaGpuOwnerJumpVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES.");
                var node = File.ReadAllLines(Path.Combine(directory, "owner-jump.txt"))[0].Split(' ')[1];
                var camera = new GameObject("Owner jump camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -20);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "owner-jump.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                holder = new GameObject("Owner jump holder").transform;
                holder.SetPositionAndRotation(new Vector3(1, .5f, 1), Quaternion.Euler(0, 17, 0));
                begin = holder.position;
                var owner = new GameObject("Owner jump");
                owner.transform.SetParent(holder, false);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                label = "before any jump";
                from = to = Matrix4x4.identity;
                stepFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.frameCount < stepFrame + FramesPerStep) return;
            try
            {
                Says();
                stepFrame = Time.frameCount;
                switch (step++)
                {
                    case 0:
                        label = "ReportOwnerDiscontinuity";
                        from = Matrix4x4.TRS(new Vector3(2, -1, 4), Quaternion.AngleAxis(40, new Vector3(1, 2, 3).normalized), Vector3.one);
                        to = Matrix4x4.TRS(new Vector3(-3, .5f, 1), Quaternion.AngleAxis(-63, new Vector3(-1, 1, .5f).normalized), Vector3.one);
                        effect.ReportOwnerDiscontinuity(from, to, kind = 7);
                        ++jumps;
                        break;
                    case 1: // what the last jump said stays
                        label = "an ordinary move";
                        holder.position += new Vector3(.25f, 0, 0);
                        break;
                    case 2:
                        label = "ReportOwnerJump";
                        from = effect.transform.localToWorldMatrix;
                        holder.SetPositionAndRotation(new Vector3(0, 3, 2), Quaternion.Euler(52, 0, 0));
                        effect.ReportOwnerJump(kind = 3);
                        nextIsNow = true;
                        ++jumps;
                        break;
                    case 3:
                        label = "a new parent";
                        from = effect.transform.localToWorldMatrix;
                        var other = new GameObject("Owner jump other").transform;
                        other.SetPositionAndRotation(new Vector3(-1, 1, -1), Quaternion.Euler(0, 0, -23));
                        effect.transform.SetParent(other, false);
                        kind = LiberaFxEffect.DiscontinuityKindReattach;
                        ++jumps;
                        break;
                    default:
                        EditorApplication.update -= Check;
                        File.WriteAllText(ResultPath, report + "PASS: Unity GPU particles read Owner Discontinuity\n");
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Says()
        {
            Require(string.IsNullOrEmpty(effect.LastError), label + ": " + effect.LastError);
            if (nextIsNow) to = effect.transform.localToWorldMatrix;
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            var alive = particles.Where(p => p.Alive).ToArray();
            Require(alive.Length > 0, "A GPU particle is alive.");
            Vector4 color = alive[0].Color;
            var offset = (Vector3)(to.GetColumn(3) - from.GetColumn(3));
            var moved = (to * from.inverse).MultiplyPoint3x4(begin + new Vector3(1, 2, 3)) - begin;
            report += $"{label}: color {color:F5} offset {alive[0].Velocity:F5} / {offset:F5} moved {alive[0].Position:F5} / {moved:F5}\n";
            Require(color.x == jumps, $"{label}: {jumps} jumps, not {color.x}");
            Require(color.y == kind, $"{label}: kind {kind}, not {color.y}");
            Require(Math.Abs(color.z - offset.magnitude) < 1e-3, $"{label}: distance {offset.magnitude}, not {color.z}");
            Require((alive[0].Velocity - offset).magnitude < 1e-3, $"{label}: offset");
            Require((alive[0].Position - moved).magnitude < 1e-3, $"{label}: the Delta Matrix moves the point elsewhere");
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
