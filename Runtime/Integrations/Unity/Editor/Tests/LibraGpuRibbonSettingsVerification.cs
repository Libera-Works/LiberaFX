using System;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Explicit, allocation-only validation; does not launch a player, submit
    // GPU commands, inspect pixels, or establish GPU feature acceptance.
    public static class LibraGpuRibbonSettingsVerification
    {
        const BindingFlags Instance = BindingFlags.Instance | BindingFlags.NonPublic;
        static readonly Type Settings = typeof(LibraGpuParticleRuntime).Assembly.GetType("LiberaFx.Unity.LibraGpuRibbonSettings", true);
        static readonly Type Key = Settings.GetNestedType("Key", BindingFlags.NonPublic);
        static readonly Type Wave = Settings.GetNestedType("Wave", BindingFlags.NonPublic);

        static object Make(Type type, params object[] args) =>
            Activator.CreateInstance(type, Instance, null, args, null);
        static object MakeSettings(int capacity, int planes, int points, double distance,
            double scale, Array keys, object wave = null) =>
            Make(Settings, capacity, planes, points, distance, scale, keys, wave);
        static object MakeKey(double distance, double value = 1) =>
            Make(Key, distance, value, 0d, 0d, 1d/3d, 1d/3d, 1);
        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
        static void Reject(Action action)
        {
            try { action(); }
            catch (TargetInvocationException error) when (error.InnerException is ArgumentException) { return; }
            throw new InvalidOperationException("Invalid private Ribbon settings were accepted.");
        }

        [MenuItem("LiberaFx/Verify private GPU Ribbon settings")]
        public static void Run()
        {
            var profile=Array.CreateInstance(Key, 2);
            profile.SetValue(MakeKey(0), 0);
            profile.SetValue(MakeKey(1), 1);
            var wave=Make(Wave, .5d, 2d, -10d, 1d);
            var settings=MakeSettings(64, 2, 8, .0001d, 2d, profile, wave);
            var packed=(Vector4[])Settings.GetMethod("CopyPackedKeys", Instance).Invoke(settings, null);
            Require(packed.Length==4 && packed[1].w==3, "Default-weight flags or key count lost.");
            var storedDistance=(float)Settings.GetField("minDistance", Instance).GetValue(settings);
            Require(storedDistance==(float).0001d && (double)storedDistance<.0001d,
                "The valid lower-bound double must survive float conversion.");
            Require((bool)Settings.GetProperty("Indirect",Instance).GetValue(settings) &&
                (int)Settings.GetProperty("VertexCount",Instance).GetValue(settings)==86016,
                "Advanced maximum vertex allocation or indirect mode mismatch.");
            var legacy=MakeSettings(256,1,0,0,0,null);
            Require(!(bool)Settings.GetProperty("Indirect",Instance).GetValue(legacy) &&
                (int)Settings.GetProperty("VertexCount",Instance).GetValue(legacy)==1536,
                "Legacy direct allocation changed.");
            profile.SetValue(MakeKey(.5), 0);
            packed[0]=Vector4.one;
            packed=(Vector4[])Settings.GetMethod("CopyPackedKeys", Instance).Invoke(settings, null);
            Require(packed[0].x==0, "Settings did not freeze their source keys.");
            Reject(() => MakeSettings(65, 1, 2, .0001d, 0, null));
            Reject(() => MakeSettings(64, 1, 9, .0001d, 0, null));
            Reject(() => MakeSettings(0, 1, 0, 0, 0, null));
            Reject(() => MakeSettings(257, 1, 0, 0, 0, null));
            Reject(() => MakeSettings(64, 1, 2, double.NaN, 0, null));
            Reject(() => MakeSettings(64, 1, 2, 10000.00001d, 0, null));
            Reject(() => MakeSettings(1, 3, 0, 0, 0, null));
            Reject(() => MakeSettings(1, 1, 2, .000099999d, 0, null));
            Reject(() => MakeSettings(1, 1, 0, 0, 0, null, wave));
            Reject(() => MakeSettings(1, 1, 0, 0, 10001, profile));
            var collapsed=Array.CreateInstance(Key, 2);
            collapsed.SetValue(MakeKey(.5), 0);
            collapsed.SetValue(MakeKey(.5000000001), 1);
            Reject(() => MakeSettings(1, 1, 0, 0, 1, collapsed));
            var tiny=Array.CreateInstance(Key, 1);
            tiny.SetValue(MakeKey(0, 1e-40), 0);
            Reject(() => MakeSettings(1, 1, 0, 0, 1, tiny));
            Debug.Log("Private GPU Ribbon settings validation passed (no GPU work).");
        }
    }
}
