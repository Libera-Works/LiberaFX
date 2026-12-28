using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #376: a fast weapon with more instances than its limit (Tests/InstanceLimitFixtures.cs). The effect goes on, says
    // once which Spawnable Group is at which limit, and spawns again when there is room.
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        public static void RunInstanceLimitEditorBatch()
        {
            RequireIsolatedProject();
            const string resultFile = "source-batch-instance-limit-result.txt";
            try
            {
                VerifyInstanceLimit();
                VerifyFullEventQueue();
                VerifySharedModel();
                VerifyFluidMemory();
                File.WriteAllText(Path.Combine(ProjectRoot, resultFile),
                    "PASS: spawns over the limit left out and counted; one warning; new instances when there is room; no frame lost with a full event queue; a hundred instances share one model; fluids up to the memory of an effect\n");
                Debug.Log("PASS source-batch instance limit acceptance.");
            }
            catch (Exception error)
            {
                File.WriteAllText(Path.Combine(ProjectRoot, resultFile), "FAIL\n" + error);
                Debug.LogException(error);
                LiberaVerification.End(2);
            }
        }

        // More events wait than the host's queue holds, so the frame's advance is refused until they are read. The frame is
        // not lost: every shot spawned, the effect plays on, and its time moved by the whole frame.
        private static void VerifyFullEventQueue()
        {
            const int shots = 8;
            const double delta = 1.0 / 60;
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_LIMIT_FIXTURE");
            var container = File.ReadAllBytes(Path.ChangeExtension(fixture, ".container"));
            var owner = new GameObject("Full event queue owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            LiberaFxEffect component = null;
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                component = owner.AddComponent<LiberaFxEffect>();
                using (var settings = new SerializedObject(component))
                {
                    settings.FindProperty("eventCapacity").intValue = 2;
                    settings.ApplyModifiedPropertiesWithoutUndo();
                }
                Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "Could not configure the weapon.");
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok && component.AdvancePreview(delta) == NativeResult.Ok,
                    "The weapon failed to play: " + component.LastError);
                // The host's own call: the component's reads the events at once, and nothing would wait.
                void Fire()
                {
                    for (var shot = 0; shot < shots; ++shot)
                        Require(component.PlayingHost.FireGameSignal("fire") == NativeResult.Ok, "A shot was refused.");
                }
                // So many shots do make the host refuse. It may refuse only once until events are read, so this is asked
                // apart from the frame below, which must meet a refusal of its own.
                Fire();
                Require(component.PlayingHost.Advance(delta, 0) == NativeResult.QueueRejected,
                    "The host must refuse to advance while the events wait.");
                Require(component.AdvancePreview(2 * delta) == NativeResult.Ok, "The first shots stopped the effect: " + component.LastError);
                Fire();
                var result = component.AdvancePreview(3 * delta);
                var alive = Enumerable.Range(1, 64)
                    .Count(id => component.GetInstanceTarget(container, (ulong)id, out _) == NativeResult.Ok);
                Require(result == NativeResult.Ok && component.PlayingHost != null, "The effect must play on, got " + result + ": " + component.LastError);
                Require(alive == 2 * shots, "Every shot must spawn, got " + alive);
                Require(component.PlayingHost.GetTimeSnapshot(out var clock) == NativeResult.Ok &&
                    Math.Abs(clock.realTime - 3 * delta) < 1e-9 && Math.Abs(component.EffectTime - 3 * delta) < 1e-9,
                    "The time must move by the whole frame: " + clock.realTime);
            }
            finally
            {
                if (component) component.Stop();
                if (owner) { owner.SetActive(false); Object.DestroyImmediate(owner); }
                Object.DestroyImmediate(package);
                Object.DestroyImmediate(bindings);
            }
        }

        // #394: a hundred shots show one model. It is there once, so it counts once against the 128 MiB of models that Unity gives an effect; two rounds.
        private static void VerifySharedModel()
        {
            const int shots = 100;
            var fixture = Path.Combine(Path.GetDirectoryName(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_LIMIT_FIXTURE")), "SharedModel.lfxp");
            var owner = new GameObject("Shared model owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            LiberaFxEffect component = null;
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "Could not configure the weapon with a model.");
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "The weapon with a model failed to play: " + component.LastError);
                var time = 0.0;
                void Frame(int count)
                {
                    for (var shot = 0; shot < count; ++shot)
                        Require(component.SendSignal("fire") == NativeResult.Ok, "A shot was refused.");
                    time += 1.0 / 60;
                    var result = component.AdvancePreview(time);
                    Require(result == NativeResult.Ok, "The shots must share their model, got " + result + ": " + component.LastError);
                }
                for (var round = 0; round < 2; ++round)
                {
                    for (var frame = 0; frame < 4; ++frame) Frame(shots / 4);
                    for (var frame = 0; frame < 30; ++frame) Frame(0);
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

        // Fluids are counted by their memory and not by their number: twenty shots with two small ones each play. A shot with a
        // large one holds 144 MiB, so the fourth does not fit into the 512 MiB of an effect: the effect stops and says why.
        private static void VerifyFluidMemory()
        {
            foreach (var (file, shots, fits) in new[] { ("ManyFluids", 20, true), ("LargeFluid", 3, true), ("LargeFluid", 4, false) })
            {
                var fixture = Path.Combine(Path.GetDirectoryName(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_LIMIT_FIXTURE")), file + ".lfxp");
                var owner = new GameObject("Weapon");
                owner.SetActive(false);
                var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                LiberaFxEffect component = null;
                try
                {
                    package.SetPackageBytes(File.ReadAllBytes(fixture));
                    component = owner.AddComponent<LiberaFxEffect>();
                    Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "Could not configure " + file + ".");
                    owner.SetActive(true);
                    Require(component.Play() == NativeResult.Ok, file + " failed to play: " + component.LastError);
                    for (var shot = 0; shot < shots; ++shot)
                        Require(component.SendSignal("fire") == NativeResult.Ok, "A shot was refused.");
                    var result = component.AdvancePreview(1.0 / 60);
                    var why = component.LastError ?? "";
                    if (fits) Require(result == NativeResult.Ok, $"{shots} shots of {file} must play, got {result}: {why}");
                    else Require(result != NativeResult.Ok && why.Contains("'Weapon' needs 144 MiB more") && why.Contains("holds 432 MiB") &&
                        why.Contains("may hold 512 MiB"), $"The fourth large fluid must be refused with a reason, got {result}: {why}");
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

        private static void VerifyInstanceLimit()
        {
            const int limit = 4;
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_LIMIT_FIXTURE");
            Require(Path.IsPathRooted(fixture ?? "") && File.Exists(fixture), "Supply compiler-produced InstanceLimit.lfxp.");
            var container = File.ReadAllBytes(Path.ChangeExtension(fixture, ".container"));
            var owner = new GameObject("Instance limit owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            LiberaFxEffect component = null;
            var warnings = 0;
            var warning = "";
            void OnLog(string text, string stack, LogType type)
            {
                if (type != LogType.Warning || !text.Contains("Spawnable Group")) return;
                ++warnings;
                warning = text;
            }
            Application.logMessageReceived += OnLog;
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                component = owner.AddComponent<LiberaFxEffect>();
                using (var settings = new SerializedObject(component))
                {
                    settings.FindProperty("m_MaxActivePerTemplate").intValue = limit;
                    settings.ApplyModifiedPropertiesWithoutUndo();
                }
                Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "Could not configure the weapon.");
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "The weapon failed to play: " + component.LastError);
                var time = 0.0;
                void Frame(int shots)
                {
                    for (var shot = 0; shot < shots; ++shot)
                        Require(component.SendSignal("fire") == NativeResult.Ok, "A shot over the limit must not be an error.");
                    time += 1.0 / 60;
                    var result = component.AdvancePreview(time);
                    Require(result == NativeResult.Ok, "The effect must go on, got " + result + ": " + component.LastError);
                }
                int Alive() => Enumerable.Range(1, 64)
                    .Count(id => component.GetInstanceTarget(container, (ulong)id, out _) == NativeResult.Ok);

                Frame(limit);
                Require(Alive() == limit && warnings == 0 && component.Statistics.GroupLimits.Count == 0,
                    "As many shots as the limit fit without a warning: " + Alive() + " alive, " + warning);
                for (var frame = 0; frame < 4; ++frame) Frame(2);
                var groups = component.Statistics.GroupLimits;
                Require(Alive() == limit && groups.Count == 1 && groups[0].Rejected == 8 && groups[0].Limit == limit &&
                    !groups[0].Memory && groups[0].Name == "Shot", "The eight shots over the limit are left out and counted.");
                Require(warnings == 1 && warning.Contains("'Shot'") && warning.Contains("limit of " + limit + " live instances") &&
                    warning.Contains("Max Active Per Template") && warning.Contains("maxActivePerTemplate"),
                    "One warning with the group, the limit and the setting, got " + warnings + ": " + warning);
                var statistics = LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 7);
                Require(statistics.Contains("\"groups\":[{\"id\":\"" + groups[0].Id +
                    "\",\"name\":\"Shot\",\"rejected\":8,\"limit\":" + limit + ",\"memory\":false}]}"),
                    "The preview's message carries the group: " + statistics);

                for (var frame = 0; frame < 30; ++frame) Frame(0);
                Require(Alive() == 0, "Every shot ended after its quarter of a second.");
                Frame(2);
                Require(Alive() == 2 && component.Statistics.GroupLimits[0].Rejected == 8, "There is room again: both new shots live.");
                Frame(5);
                Require(Alive() == limit && component.Statistics.GroupLimits[0].Rejected == 11 && warnings == 1,
                    "At the limit again the count goes on, without another warning.");
                Require(component.Stop() == NativeResult.Ok, "Stop failed.");
            }
            finally
            {
                Application.logMessageReceived -= OnLog;
                if (component) component.Stop();
                if (owner) { owner.SetActive(false); Object.DestroyImmediate(owner); }
                Object.DestroyImmediate(package);
                Object.DestroyImmediate(bindings);
            }
        }
    }
}
