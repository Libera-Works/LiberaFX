using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
#if LIBERA_UNITY_SPLINES
using Unity.Mathematics;
using UnityEngine.Splines;
#endif

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #164 engine content, as Unreal's Libera.Runtime.EngineContent.SocketAttach. Fixture: CommentImageSmokeTests
    /// --engine-content-fixtures DIR; LIBERAFX_UNITY_ENGINE_CONTENT_FIXTURES=DIR. attach.lfxp holds three one-particle
    /// systems pinned to (1, 0, 0), (0, 2, 0) and (0, 0, 3) m of their owner (Owner Matrix -> Draw Matrix). The effect's
    /// object is a child of a bone Transform of a character that moves, turns and has scale 2 while the bone moves and
    /// turns; each pin's uploaded sprite must sit at the effect object's world matrix applied to its local point, every
    /// frame. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaEngineContentAttachVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_ENGINE_CONTENT_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_UNITY_ENGINE_CONTENT_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "attach.lfxp"));
                var lines = File.ReadAllLines(Path.Combine(directory, "attach.txt"))
                    .Select(line => line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries)).Where(parts => parts.Length > 1).ToArray();
                var frames = int.Parse(lines.Single(parts => parts[0] == "frames")[1], CultureInfo.InvariantCulture);
                var pins = lines.Where(parts => parts[0] == "pin")
                    .Select(parts => new Vector3(Parse(parts[1]), Parse(parts[2]), Parse(parts[3]))).ToArray();
                Require(frames > 0 && pins.Length == 3, "attach.txt names the frames and three pins.");
                Scenario(bytes, frames, pins);
            }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Engine content attach FAILED: " + failure);
            else Debug.Log("PASS: an effect on a bone Transform follows the bone, its rotation and the character's scale every frame");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static void Scenario(byte[] bytes, int frames, Vector3[] pins)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var view = cameraObject.AddComponent<Camera>();
            var target = new RenderTexture(64, 48, 24);
            cameraObject.transform.position = new Vector3(0, 3, -15);
            var character = new GameObject("Character");
            var bone = new GameObject("Hand bone").transform;
            bone.SetParent(character.transform, false);
            var holder = new GameObject("Effect on the hand");
            holder.transform.SetParent(bone, false);
            void Pose(int frame)
            {
                var t = frame / 60f;
                character.transform.SetPositionAndRotation(new Vector3(-1 + 3 * t, 0.5f, 2), Quaternion.Euler(0, 30 + 90 * t, 0));
                character.transform.localScale = Vector3.one * 2;
                bone.localPosition = new Vector3(0, 1 + 0.6f * t, 0.25f);
                bone.localRotation = Quaternion.Euler(20 + 40 * t, 0, 10);
            }
            Pose(0);
            holder.SetActive(false);
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var component = holder.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, "Configuration failed: " + component.LastError);
            holder.SetActive(true);
            Require(component.Play() == NativeResult.Ok, "attach.lfxp does not play: " + component.LastError);
            for (var frame = 1; frame <= frames; ++frame)
            {
                Pose(frame);
                Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, "Advance failed: " + component.LastError);
                view.targetTexture = target;
                view.Render();
                view.targetTexture = null;
            }
            // The uploaded sprites: rows 0-2 of each instance are its world matrix (Unity units = metres here).
            var renderers = component.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
            Require(renderers != null && renderers.Count == 3, "Three CPU sprite renderers (" + (renderers?.Count ?? 0) + ").");
            var centres = new List<Vector3>();
            foreach (var renderer in renderers)
            {
                renderer.ReadInstancesForDiagnostics(out var rows, out _);
                Require(rows.Length == 4, "One sprite instance per pin (" + rows.Length / 4 + ").");
                var world = Matrix4x4.identity;
                for (var row = 0; row < 3; ++row) world.SetRow(row, rows[row]);
                centres.Add(world.MultiplyPoint3x4(Vector3.zero));
            }
            var placed = holder.transform.localToWorldMatrix;
            Debug.Log($"ENGINE-CONTENT attach: effect object at {holder.transform.position:F4}, rotation {holder.transform.rotation.eulerAngles:F2}, scale {holder.transform.lossyScale:F4}");
            Require(Vector3.Distance(holder.transform.lossyScale, Vector3.one * 2) < 1e-4f, "The effect object has the character's scale 2.");
            foreach (var pin in pins)
            {
                var expected = placed.MultiplyPoint3x4(pin);
                var nearest = centres.Min(centre => Vector3.Distance(centre, expected));
                Debug.Log($"ENGINE-CONTENT pin {pin}: expected {expected:F4}, nearest sprite {nearest:F5} m away");
                Require(nearest < 0.01f, $"Pin {pin} m is drawn on the bone, turned and scaled with it ({nearest} m off).");
            }
        }

        static float Parse(string value) => float.Parse(value, CultureInfo.InvariantCulture);

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }

    /// <summary>
    /// #164 engine content, as Unreal's Libera.Runtime.EngineContent.SplineFollow: spline-follow.lfxp is CpuCurveOrbit on
    /// the Engine Spline slot "Rail" with Follow Curve at 1/16 of the loop a second and no orbit radius. A Spline
    /// Container on the effect's object is a closed circle of radius 3 m in the XZ plane; the 8 particles are born on the
    /// 45 degree grid of that circle and after 60 frames of 1/60 s each has ridden 22.5 degrees along it, still on the
    /// circle. Play Mode with Time.captureDeltaTime = 1/60. Needs com.unity.splines. Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEngineContentSplineFollowVerification
    {
        const string Key = "LiberaEngineContentSplineFollowVerification.Active";
        const float Handle = 3 * 0.5522847f;
        static LiberaFxSpawnableComponent effect;
        static byte[] systemId;
        static int particles, frames, firstFrame = -1;
        static float radius, shift;
        static float[] born;
        static int startFrame;

        static LiberaEngineContentSplineFollowVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
#if LIBERA_UNITY_SPLINES
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_ENGINE_CONTENT_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_ENGINE_CONTENT_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "spline-follow.lfxp"));
                var lines = File.ReadAllLines(Path.Combine(directory, "spline-follow.txt"))
                    .Select(line => line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries)).Where(parts => parts.Length > 1).ToArray();
                systemId = new NativeSignal(lines.Single(parts => parts[0] == "system")[1]).Id;
                var follow = lines.Single(parts => parts[0] == "follow");
                particles = int.Parse(follow[1], CultureInfo.InvariantCulture);
                radius = float.Parse(follow[2], CultureInfo.InvariantCulture);
                frames = int.Parse(follow[3], CultureInfo.InvariantCulture);
                shift = float.Parse(follow[4], CultureInfo.InvariantCulture);
                Time.captureDeltaTime = 1f / 60;
                var camera = new GameObject("Spline Follow camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var owner = new GameObject("Spline owner");
                owner.SetActive(false);
                var container = owner.AddComponent<SplineContainer>();
                var spline = container.Spline;
                spline.Clear();
                var handle = Handle * radius / 3;
                spline.Add(new BezierKnot(new float3(radius, 0, 0), new float3(0, 0, -handle), new float3(0, 0, handle), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(0, 0, radius), new float3(handle, 0, 0), new float3(-handle, 0, 0), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(-radius, 0, 0), new float3(0, 0, handle), new float3(0, 0, -handle), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(0, 0, -radius), new float3(-handle, 0, 0), new float3(handle, 0, 0), quaternion.identity), TangentMode.Broken);
                spline.Closed = true;
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
#else
                throw new InvalidOperationException("Install com.unity.splines (2.0 or later) in the verification project.");
#endif
            }
            catch (Exception error) { Finish(error); }
        }

        // The first frame with particles records where they were born; `frames` frames later they must have ridden.
        static void Check()
        {
            try
            {
                Require(Time.frameCount < startFrame + 600, "No particle was born: " + effect.LastError);
                if (effect.InspectCpuParticleCount(systemId, out var count) != NativeResult.Ok || count == 0) return;
                if (firstFrame < 0)
                {
                    firstFrame = Time.frameCount;
                    born = Offsets(count);
                    return;
                }
                if (Time.frameCount < firstFrame + frames) return;
                EditorApplication.update -= Check;
                var rode = Offsets(count);
                var report = $"grid offsets at birth {string.Join(" ", born.Select(v => v.ToString("F2")))}, after {Time.frameCount - firstFrame} frames " +
                    $"{string.Join(" ", rode.Select(v => v.ToString("F2")))} (expected {shift})";
                Debug.Log("ENGINE-CONTENT spline follow: " + report);
                Require(born.All(offset => offset < 1), "The particles are born on the 45 degree grid: " + report);
                Require(rode.All(offset => Math.Abs(offset - shift) < 2), $"Each particle has ridden {shift} degrees along the spline: " + report);
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        // How far each particle sits off the 45 degree grid of the circle, folded to 0..22.5; throws when one left the circle.
        static float[] Offsets(uint count)
        {
            Require(count == particles, $"Every particle is alive ({count} of {particles}).");
            var offsets = new float[count];
            for (var index = 0u; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(systemId, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                var p = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
                Require(Mathf.Abs(new Vector2(p.x, p.z).magnitude - radius) < 0.05f && Mathf.Abs(p.y) < 0.01f, $"Particle {index} {p} is on the circle.");
                var angle = Mathf.Atan2(p.z, p.x) * Mathf.Rad2Deg;
                var offset = ((angle % 45) + 45) % 45;
                offsets[index] = Mathf.Min(offset, 45 - offset);
            }
            return offsets;
        }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error == null) Debug.Log("PASS: Unity particles ride the Engine Spline as on Unreal");
            else Debug.LogError("Engine content spline follow FAILED: " + error);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
