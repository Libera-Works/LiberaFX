using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Instance Game IO in the editor and in Play Mode.
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        private const string InstanceGameIoPlayPending = "LiberaFx.SourceBatchGameIo.Pending";
        private const string InstanceGameIoPlayResult = "LiberaFx.SourceBatchGameIo.Result";
        private const string InstanceGameIoResultFile = "source-batch-instance-gameio-playmode-result.txt";

        public static void RunInstanceGameIoPlayModeBatch()
        {
            RequireIsolatedProject();
            Require(!EditorApplication.isPlayingOrWillChangePlaymode,
                "The isolated Editor is already changing Play Mode.");
            var resultPath = Path.Combine(ProjectRoot, InstanceGameIoResultFile);
            if (File.Exists(resultPath))
            {
                File.Delete(resultPath);
            }
            SessionState.SetBool(InstanceGameIoPlayPending, true);
            SessionState.SetInt(InstanceGameIoPlayResult, 2);
            RegisterDebugPlayModeCallbacks();
            EditorApplication.EnterPlaymode();
        }

        private static void InstanceGameIoPlayModeChanged(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(InstanceGameIoPlayPending, false))
            {
                return;
            }
            if (state == PlayModeStateChange.EnteredPlayMode)
            {
                var test = VerifyInstanceGameIo(InstanceGameIoResultFile, advanceInPlayMode: true);
                EditorApplication.update += AdvanceTest;

                void AdvanceTest()
                {
                    try
                    {
                        if (test.MoveNext())
                        {
                            return;
                        }
                        SessionState.SetInt(InstanceGameIoPlayResult, 0);
                    }
                    catch (Exception error)
                    {
                        File.WriteAllText(Path.Combine(ProjectRoot, InstanceGameIoResultFile), "FAIL\n" + error);
                        Debug.LogException(error);
                    }
                    EditorApplication.update -= AdvanceTest;
                    test.Dispose();
                    EditorApplication.ExitPlaymode();
                }
            }
            else if (state == PlayModeStateChange.EnteredEditMode)
            {
                SessionState.SetBool(InstanceGameIoPlayPending, false);
                LiberaVerification.End(SessionState.GetInt(InstanceGameIoPlayResult, 2));
            }
        }

        public static void RunInstanceGameIoEditorBatch()
        {
            RequireIsolatedProject();
            const string resultFile = "source-batch-instance-gameio-result.txt";
            try
            {
                using var test = VerifyInstanceGameIo(resultFile, advanceInPlayMode: false);
                Require(!test.MoveNext(), "Edit Mode verification must complete synchronously.");
            }
            catch (Exception error)
            {
                File.WriteAllText(Path.Combine(ProjectRoot, resultFile), "FAIL\n" + error);
                Debug.LogException(error);
                LiberaVerification.End(2);
            }
        }

        private static IEnumerator<object> VerifyInstanceGameIo(string resultFile, bool advanceInPlayMode)
        {
            Require(!advanceInPlayMode || Application.isPlaying, "Run this check only in actual Unity Play Mode.");
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURE");
            Require(Path.IsPathRooted(fixture ?? "") && File.Exists(fixture),
                "Supply compiler-produced InstanceGameIo.lfxp.");
            var containerPath = Path.ChangeExtension(fixture, ".container");
            Require(File.Exists(containerPath), "The matching binary InstanceGameIo.container is required.");
            var container = File.ReadAllBytes(containerPath);
            Require(container.Length == 16, "InstanceGameIo.container must contain exactly 16 big-endian GUID bytes.");
            var templateId = Guid.ParseExact(BitConverter.ToString(container).Replace("-", ""), "N");

            var owner = new GameObject("Instance Game I/O acceptance owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            LiberaFxEffect component = null;
            var hostEvents = new List<SpawnableHostEvent>();
            var ioEvents = new List<LiberaFxGameIoEvent>();
            var resultPath = Path.Combine(ProjectRoot, resultFile);
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(package, bindings) == NativeResult.Ok,
                    "Could not configure the compiler-produced instance Game I/O package.");
                component.HostEventReceived += hostEvents.Add;
                component.SignalReceived += ioEvents.Add;
                component.PropertyChanged += ioEvents.Add;
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok,
                    "Instance Game I/O package failed to play: " + component.LastError);

                for (var index = 0; index < 2; ++index)
                    Require(component.SendSignal("spawn") == NativeResult.Ok,
                        "Could not fire root InputSignal 'spawn'.");
                var spawned = hostEvents.Where(item => item.Kind == 1 &&
                    item.ContainerId.SequenceEqual(container)).ToArray();
                Require(spawned.Length == 2 && spawned[0].InstanceId != 0 &&
                    spawned[1].InstanceId != 0 && spawned[0].InstanceId != spawned[1].InstanceId,
                    "Two root spawn signals did not create distinct siblings in the fixture container " +
                    templateId + ".");

                var firstGeneration = 0UL;
                var secondGeneration = 0UL;
                var firstTargetResult = component.GetInstanceTarget(container, spawned[0].InstanceId,
                    out firstGeneration);
                var secondTargetResult = component.GetInstanceTarget(container, spawned[1].InstanceId,
                    out secondGeneration);
                Require(firstTargetResult == NativeResult.Ok && firstGeneration != 0 &&
                    secondTargetResult == NativeResult.Ok && secondGeneration != 0,
                    "The public instance-target facade did not resolve both generation-scoped siblings.");
                VerifyProperty(spawned[0], firstGeneration, "speed", new[] { 0d });
                VerifyProperty(spawned[1], secondGeneration, "speed", new[] { 0d });

                var firstSpeed = 17.25d;
                var secondSpeed = 29.5d;
                var firstMatrix = Enumerable.Range(0, 16).Select(index => 1.5d + index).ToArray();
                var secondMatrix = Enumerable.Range(0, 16).Select(index => 101.25d + index).ToArray();
                Require(component.SetInstanceProperty(firstGeneration, container, spawned[0].InstanceId,
                    "speed", new[] { firstSpeed }) == NativeResult.Ok &&
                    component.SetInstanceProperty(secondGeneration, container, spawned[1].InstanceId,
                    "speed", new[] { secondSpeed }) == NativeResult.Ok &&
                    component.SetInstanceProperty(firstGeneration, container, spawned[0].InstanceId,
                    "matrix", firstMatrix) == NativeResult.Ok &&
                    component.SetInstanceProperty(secondGeneration, container, spawned[1].InstanceId,
                    "matrix", secondMatrix) == NativeResult.Ok,
                    "A scoped speed or Matrix input update was rejected.");

                ioEvents.Clear();
                if (advanceInPlayMode)
                {
                    var targetTime = Time.timeAsDouble + 1;
                    var deadline = EditorApplication.timeSinceStartup + 15;
                    while (Time.timeAsDouble < targetTime)
                    {
                        Require(EditorApplication.timeSinceStartup < deadline,
                            "Unity Play Mode did not advance one second before the deadline.");
                        yield return null;
                    }
                }
                else
                {
                    var lateUpdate = typeof(LiberaFxEffect).GetMethod("LateUpdate",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    var elapsed = typeof(LiberaFxEffect).GetField("realElapsed",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    Require(lateUpdate != null && elapsed != null,
                        "Could not locate the component's Unity frame-advance hook.");
                    elapsed.SetValue(component, 1d - (double)Time.deltaTime);
                    lateUpdate.Invoke(component, null);
                }
                Require(string.IsNullOrEmpty(component.LastError),
                    "Advancing the instance package failed: " + component.LastError);

                VerifyProperty(spawned[0], firstGeneration, "speed", new[] { firstSpeed });
                VerifyProperty(spawned[1], secondGeneration, "speed", new[] { secondSpeed });
                VerifyProperty(spawned[0], firstGeneration, "result", new[] { firstSpeed });
                VerifyProperty(spawned[1], secondGeneration, "result", new[] { secondSpeed });
                VerifyProperty(spawned[0], firstGeneration, "matrixResult", firstMatrix);
                VerifyProperty(spawned[1], secondGeneration, "matrixResult", secondMatrix);

                ioEvents.Clear();
                Require(component.FireInstanceSignal(firstGeneration, container,
                    spawned[0].InstanceId, "ping") == NativeResult.Ok,
                    "The targeted InstanceInputSignal 'ping' was rejected.");
                Require(ioEvents.All(item => item.Name != "pong"), "'pong' came inside the call that sent 'ping'."); // #290
                if (advanceInPlayMode) { yield return null; yield return null; }
                else NextFrame(component);
                var pong = ioEvents.Where(item => item.Name == "pong").ToArray();
                Require(pong.Length == 1 && pong[0].ContainerId.SequenceEqual(container) &&
                    pong[0].InstanceId == spawned[0].InstanceId && pong[0].Width == 0 &&
                    ioEvents.All(item => item.Name != "pong" || item.InstanceId != spawned[1].InstanceId),
                    "Targeted ping did not produce exactly one isolated sibling InstanceOutputSignal 'pong'.");
                Require(component.GetInstanceTarget(container, spawned[1].InstanceId,
                    out var liveSiblingGeneration) == NativeResult.Ok &&
                    liveSiblingGeneration == secondGeneration,
                    "Dispatching ping retired or retargeted the sibling instance.");
                VerifyProperty(spawned[1], secondGeneration, "result", new[] { secondSpeed });
                VerifyProperty(spawned[1], secondGeneration, "matrixResult", secondMatrix);

                VerifyNoAllocations();
                Require(component.Stop() == NativeResult.Ok, "Instance Game I/O cleanup Stop failed.");
                File.WriteAllText(resultPath,
                    "PASS: compiler fixture sibling targets; scoped speed/result and 16-lane matrix/matrixResult; targeted ping/pong\n");
                Debug.Log("PASS source-batch instance Game I/O acceptance (" +
                    (advanceInPlayMode ? "Play Mode" : "Edit Mode") + ").");

                // #593: a call by name and the key of an instance allocate nothing.
                void VerifyNoAllocations()
                {
                    var speed = new[] { secondSpeed };
                    var instance = spawned[1].InstanceId;
                    Require(new LiberaFxTemplateKey(container).Equals(new LiberaFxTemplateKey(templateId)) &&
                        new LiberaFxTemplateKey(container).ToString() == templateId.ToString("D"), "A template's key is not its id.");
                    var scopes = new Dictionary<LiberaFxScopeKey, int>
                    {
                        { new LiberaFxScopeKey(container, spawned[0].InstanceId), 1 }, { new LiberaFxScopeKey(container, instance), 2 }
                    };
                    var ok = true;
                    var kept = new LiberaFxName("speed");
                    Action calls = () =>
                    {
                        for (var index = 0; index < 20; ++index)
                        {
                            ok &= component.SetInstanceProperty(secondGeneration, container, instance, "speed", speed) == NativeResult.Ok;
                            ok &= component.SetInstanceProperty(secondGeneration, container, instance, kept, speed) == NativeResult.Ok;
                            ok &= scopes.TryGetValue(new LiberaFxScopeKey(container, instance), out var found) && found == 2;
                            ok &= !scopes.ContainsKey(new LiberaFxScopeKey(container, ulong.MaxValue));
                        }
                    };
                    calls();
                    var allocations = LiberaManagedAllocations.Count(calls);
                    Require(ok && allocations == 0, "20 calls by name and keys of instances: " + allocations + " allocations.");
                }

                void VerifyProperty(SpawnableHostEvent target, ulong generation, string name, double[] expected)
                {
                    Require(component.GetInstanceProperty(generation, container, target.InstanceId,
                        name, out var actual) == NativeResult.Ok && actual != null &&
                        actual.Length == expected.Length,
                        "Could not read scoped instance property '" + name + "'.");
                    for (var lane = 0; lane < expected.Length; ++lane)
                        Require(Math.Abs(actual[lane] - expected[lane]) < 1e-8,
                            "Scoped instance property '" + name + "' differed at lane " + lane + ".");
                }

            }
            finally
            {
                if (component) component.Stop();
                if (owner) { owner.SetActive(false); Object.DestroyImmediate(owner); }
                Object.DestroyImmediate(package);
                Object.DestroyImmediate(bindings);
            }
        }
    }
}
