using System;
using System.IO;
using UnityEditor;
using UnityEngine;
#if LIBERA_UNITY_SPLINES
using Unity.Mathematics;
using UnityEngine.Splines;
#endif

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Engine Spline Point Sets (#105), as Unreal's Libera.Runtime.PointSetEngineSpline and Godot's
    /// point_set_engine_spline_smoke.gd: the CpuMeshSurface sample with its sphere replaced by the Engine Spline slot
    /// "Rail", emitting 256 particles evenly along it. A Spline Container on the effect's object (the default binding)
    /// holds a closed Bezier circle of radius 3 in the XZ plane; every particle starts on it. Needs com.unity.splines.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPointSetEngineSplineVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetEngineSplineVerification
    {
        const string Key = "LiberaPointSetEngineSplineVerification.Active";
        const float Handle = 3 * 0.5522847f;
        static LiberaFxSpawnableComponent effect;
        static byte[] systemId;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "point-set-engine-spline-verification.txt");

        static LiberaPointSetEngineSplineVerification() => EditorApplication.playModeStateChanged += Changed;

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
#if LIBERA_UNITY_SPLINES
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "engine-spline.lfxp"));
                systemId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "engine-spline.system.txt")).Trim()).Id;
                var camera = new GameObject("Engine Spline camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var owner = new GameObject("Spline owner");
                owner.SetActive(false);
                var container = owner.AddComponent<SplineContainer>();
                var spline = container.Spline;
                spline.Clear();
                // Arrive (TangentIn) and leave (TangentOut) handles round the circle, counter-clockwise seen from +Y as on Godot.
                spline.Add(new BezierKnot(new float3(3, 0, 0), new float3(0, 0, -Handle), new float3(0, 0, Handle), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(0, 0, 3), new float3(Handle, 0, 0), new float3(-Handle, 0, 0), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(-3, 0, 0), new float3(0, 0, Handle), new float3(0, 0, -Handle), quaternion.identity), TangentMode.Broken);
                spline.Add(new BezierKnot(new float3(0, 0, -3), new float3(-Handle, 0, 0), new float3(Handle, 0, 0), quaternion.identity), TangentMode.Broken);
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

        // The first frame with particles: the burst has taken one step (0.05 m along the curve's normal at most).
        static void Check()
        {
            try
            {
                Require(Time.frameCount < startFrame + 600, "No particle was born: " + effect.LastError);
                if (effect.InspectCpuParticleCount(systemId, out var count) != NativeResult.Ok || count == 0) return;
                EditorApplication.update -= Check;
                int onCircle = 0, positiveX = 0, positiveZ = 0;
                var first = Vector3.zero;
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(systemId, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                    var p = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
                    if (index == 0) first = p;
                    if (Mathf.Abs(new Vector2(p.x, p.z).magnitude - 3) < 0.05f && Mathf.Abs(p.y) < 0.1f) ++onCircle;
                    if (p.x > 0) ++positiveX;
                    if (p.z > 0) ++positiveZ;
                }
                var report = $"CPU {count} particles, {onCircle} on the circle, {positiveX} +x, {positiveZ} +z, first {first}\n" + Slots();
                Require(count == 256, "The burst is alive: " + report);
                Require(onCircle == count, "Every particle starts on the Spline Container's circle: " + report);
                Require(positiveX > 100 && positiveZ > 100, "The particles go all the way round: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Engine Spline Point Sets match Unreal\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        // What the effect sent: the package's Engine Spline slots and the knots of each spline.
        static string Slots()
        {
            const System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance;
            var type = typeof(LiberaFxSpawnableComponent);
            var slots = (string[])type.GetField("curveSlots", flags).GetValue(effect);
            var maxima = (uint[])type.GetField("curveSlotMaxima", flags).GetValue(effect);
            var sent = (System.Collections.IDictionary)type.GetField("sentSplineKnots", flags).GetValue(effect);
            var text = "slots:";
            for (var index = 0; index < slots.Length; ++index) text += $" {slots[index]} (up to {maxima[index]})";
            foreach (System.Collections.DictionaryEntry entry in sent) text += $", sent {entry.Key}: {((float[])entry.Value).Length - 1} floats";
            return text + "\n";
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
