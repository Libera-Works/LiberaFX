using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Called explicitly by an isolated project's verification runner. No launch,
    // imports, user settings, asset writes, global time, or existing objects are
    // changed. Supply a package with a repeatable root spawn signal and bindings.
    public static class LiberaFxScopedForceVerification
    {
        [Serializable]
        private sealed class FixtureIds { public string spawnSignal = string.Empty; }

        // Explicit batch entry point for a dedicated local verification project only.
        public static void RunBatch()
        {
            var resultPath = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "scoped-force-result.txt");
            LiberaFxEffectAsset package = null;
            LiberaFxUnityBindingAsset bindings = null;
            Material material = null;
            GameObject primitive = null;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SCOPED_FIXTURE_DIR");
                Require(!string.IsNullOrEmpty(directory) && Path.IsPathRooted(directory),
                    "Supply an absolute compiler-produced adapter fixture directory.");
                var ids = JsonUtility.FromJson<FixtureIds>(File.ReadAllText(Path.Combine(directory, "GameIo.identities.json")));
                package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                package.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "GameIo.lfxp")));
                var shader = Shader.Find("Standard");
                Require(shader && shader.isSupported, "The isolated project requires a supported Standard shader.");
                material = new Material(shader);
                primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
                primitive.SetActive(false);
                bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var serialized = new SerializedObject(bindings);
                var assets = serialized.FindProperty("renderAssets");
                assets.arraySize = 1;
                var asset = assets.GetArrayElementAtIndex(0);
                asset.FindPropertyRelative("assetIdentity").stringValue = "/Engine/BasicShapes/Cube.Cube";
                asset.FindPropertyRelative("mesh").objectReferenceValue = primitive.GetComponent<MeshFilter>().sharedMesh;
                var defaults = asset.FindPropertyRelative("defaultMaterials");
                defaults.arraySize = 1;
                defaults.GetArrayElementAtIndex(0).objectReferenceValue = material;
                var tintNames = asset.FindPropertyRelative("defaultTintPropertyNames");
                tintNames.arraySize = 1;
                tintNames.GetArrayElementAtIndex(0).stringValue = "_Color";
                var materials = serialized.FindProperty("materials");
                materials.arraySize = 1;
                var binding = materials.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("assetIdentity").stringValue = "builtin:unlit-color";
                binding.FindPropertyRelative("material").objectReferenceValue = material;
                binding.FindPropertyRelative("tintPropertyName").stringValue = "_Color";
                binding.FindPropertyRelative("parameterMappings").arraySize = 0;
                serialized.ApplyModifiedPropertiesWithoutUndo();
                Run(package, bindings, ids.spawnSignal, false);
                File.WriteAllText(resultPath, "PASS: actual native scoped force, independent EndRequest, renderer cleanup and restart\n");
            }
            catch (Exception error)
            {
                File.WriteAllText(resultPath, "FAIL\n" + error);
                Debug.LogException(error);
                LiberaVerification.End(2);
            }
            finally
            {
                if (primitive) UnityEngine.Object.DestroyImmediate(primitive);
                if (bindings) UnityEngine.Object.DestroyImmediate(bindings);
                if (package) UnityEngine.Object.DestroyImmediate(package);
                if (material) UnityEngine.Object.DestroyImmediate(material);
            }
        }

        public static void Run(LiberaFxEffectAsset package, LiberaFxUnityBindingAsset bindings,
            string rootSpawnSignalGuid, bool requireGpu)
        {
            if (!package || !Guid.TryParse(rootSpawnSignalGuid, out _))
                throw new ArgumentException("Supply an isolated package and its repeatable root spawn entry UUID.");
            var owner = new GameObject("LIBERA FX scoped force isolated verification");
            owner.SetActive(false);
            try
            {
                var component = owner.AddComponent<LiberaFxEffect>();
                var serialized = new SerializedObject(component);
                serialized.FindProperty("package").objectReferenceValue = package;
                serialized.FindProperty("engineBindings").objectReferenceValue = bindings;
                serialized.FindProperty("playOnEnable").boolValue = false;
                serialized.FindProperty("timeScale").floatValue = 0;
                serialized.ApplyModifiedPropertiesWithoutUndo();
                var events = new List<SpawnableHostEvent>();
                component.HostEventReceived += events.Add;
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok && LiberaEffectFrames.Now(component) == NativeResult.Ok, "Initial playback failed.");
                events.Clear();
                Require(component.NotifyEndRequest(rootSpawnSignalGuid) == NativeResult.Ok &&
                    component.NotifyEndRequest(rootSpawnSignalGuid) == NativeResult.Ok && LiberaEffectFrames.Now(component) == NativeResult.Ok,
                    "Root EndRequest did not execute both user signal arrivals.");
                var spawns = events.Where(item => item.EventKind == SpawnableHostEventKind.Spawn).ToArray();
                Require(spawns.Length == 2 && spawns[0].ContainerId.SequenceEqual(spawns[1].ContainerId),
                    "Fixture must create exactly one same-template child per request.");
                var first = spawns[0];
                var sibling = spawns[1];
                // Scopes own a scene object only for GPU work; the component reports every scope.
                Require(component.HasRenderScope(0) && component.HasRenderScope(first.InstanceId) &&
                    component.HasRenderScope(sibling.InstanceId), "Expected root and child render scopes.");
                var firstScope = FindGpuScope(owner, first);
                var gpu = firstScope ? component.GpuParticles().Where(item => item.Owner.transform == firstScope).ToArray()
                    : Array.Empty<LiberaGpuParticleRuntime>();
                if (requireGpu) Require(gpu.Length > 0 && gpu.All(item => item.IsRunning),
                    "GPU fixture must own running GPU work in each child.");
                var before = component.ActiveRenderScopeCount;
                events.Clear();
                Require(component.ForceTerminateChild(first.ContainerId, first.InstanceId) == NativeResult.Ok,
                    "Child force failed.");
                Require(component.ActiveRenderScopeCount == before - 1 &&
                    !component.HasRenderScope(first.InstanceId) && (!firstScope || !firstScope.gameObject.activeInHierarchy) &&
                    component.HasRenderScope(sibling.InstanceId) && component.HasRenderScope(0),
                    "Force did not retire exactly the affected scope.");
                Require(gpu.All(item => !item.IsRunning && !item.IsConfigured),
                    "Forced GPU work remained running/configured.");
                Require(LiberaEffectFrames.Now(component) == NativeResult.Ok && events.Count == 1 &&
                    events[0].EventKind == SpawnableHostEventKind.ForceTerminated && events[0].InstanceId == first.InstanceId &&
                    events[0].ContainerId.SequenceEqual(first.ContainerId),
                    "Force was not forwarded once with the exact identity (or synthesized Destroy).");
                Require(component.ForceTerminateChild(first.ContainerId, first.InstanceId) == NativeResult.Ok &&
                    LiberaEffectFrames.Now(component) == NativeResult.Ok && events.Count == 1, "Duplicate force replayed a notification.");
                events.Clear();
                Require(component.ForceTerminate() == NativeResult.Ok && component.IsForceTerminated &&
                    component.ActiveRenderScopeCount == 0, "Whole-effect force retained root/child render scopes.");
                Require(LiberaEffectFrames.Now(component) == NativeResult.Ok && component.State == LiberaFxEffectState.Finished && events.Count == 0,
                    "The frame after a whole-effect force ends the play, and its instances say nothing of their own.");
                Require(component.ForceTerminate() == NativeResult.Ok, "A second whole-effect force.");
                Require(component.Play() == NativeResult.Ok && !component.IsForceTerminated,
                    "Restart after force failed.");
                var reentrantForce = NativeResult.NotReady;
                Action<SpawnableHostEvent> forceOnSpawn = item =>
                {
                    if (item.EventKind == SpawnableHostEventKind.Spawn)
                        reentrantForce = component.ForceTerminate();
                };
                component.HostEventReceived += forceOnSpawn;
                Require(component.NotifyEndRequest(rootSpawnSignalGuid) == NativeResult.Ok &&
                    LiberaEffectFrames.Now(component) == NativeResult.Ok && reentrantForce == NativeResult.Ok && component.ActiveRenderScopeCount == 0,
                    "Force from an event callback retained/resurrected a stale render scope.");
                component.HostEventReceived -= forceOnSpawn;
                Require(component.Stop() == NativeResult.Ok, "Cleanup Stop failed after restart.");
            }
            finally
            {
                owner.SetActive(false); // stop immediately, even when Destroy is deferred
                if (Application.isPlaying) UnityEngine.Object.Destroy(owner);
                else UnityEngine.Object.DestroyImmediate(owner);
            }
        }

        // The scene object of a child scope that runs GPU work (null for CPU-only scopes).
        private static Transform FindGpuScope(GameObject owner, SpawnableHostEvent item)
        {
            var hex = string.Concat(item.ContainerId.Select(value => value.ToString("x2", CultureInfo.InvariantCulture)));
            var template = Guid.ParseExact(hex, "N").ToString();
            return owner.transform.Find("Libera FX Spawnable GPU " + template + " #" +
                item.InstanceId.ToString(CultureInfo.InvariantCulture));
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
