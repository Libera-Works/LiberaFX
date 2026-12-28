using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #196 signals that carry a value (docs/design/signal-values.md), through the public component API.
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        public static void RunSignalValueEditorBatch()
        {
            RequireIsolatedProject();
            const string resultFile = "source-batch-signal-value-result.txt";
            try
            {
                VerifySignalValues(resultFile);
            }
            catch (Exception error)
            {
                File.WriteAllText(Path.Combine(ProjectRoot, resultFile), "FAIL\n" + error);
                Debug.LogException(error);
                LiberaVerification.End(2);
            }
        }

        // One frame of the component in Edit Mode, 1/60 s after the one before.
        private static void NextFrame(LiberaFxEffect component) => component.StepAlone(1d / 60);

        private static int Occurrences(string text, string part) => (text.Length - text.Replace(part, "").Length) / part.Length;

        // #445: an effect that divides by 0 after half a second stops, and the preview's message names the node.
        private static void VerifyPreviewFailure(string folder)
        {
            var wrong = File.ReadAllText(Path.Combine(folder, "PreviewFailure.node"));
            var owner = new GameObject("Preview failure owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var component = owner.AddComponent<LiberaFxEffect>();
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(Path.Combine(folder, "PreviewFailure.lfxp")));
                component.KeepsPreviewReport = true; // as the live preview does
                Require(component.ConfigureForSession(package, null) == NativeResult.Ok, "Could not configure the failing package.");
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "The failing package must start: " + component.LastError);
                Require(!(LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 8) ?? "").Contains("\"effects\""), "An effect without an error and Signals has no report.");
                for (var step = 0; step < 60; ++step) NextFrame(component);
                var failed = LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 8);
                Require(failed != null && failed.Contains("\"effects\":[{\"failure\":{\"result\":9,\"nodes\":[\"" + wrong), "The error must name " + wrong + ": " + failed);
                Require(component.Play() == NativeResult.Ok && !(LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 9) ?? "").Contains("\"failure\""), "The next play must not repeat it.");
            }
            finally
            {
                component.Stop();
                owner.SetActive(false);
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(package);
            }
        }

        // The live preview of such an effect: its error is told once, and the next program plays without it. The same for an effect
        // that fails in its first step.
        private static void VerifyPreviewAfterFailure(string folder, byte[] good)
        {
            byte[] Program(ulong sequence, byte[] package) => LiberaFxWssPreviewVerification.Program(sequence, package);
            using (var link = new LiberaFxTestPreviewLink())
            {
                bool Report() => link.Sent.Exists(text => text.StartsWith("{\"type\":\"statistics\"", StringComparison.Ordinal) && text.Contains("\"failure\""));
                Require(link.Feed(Program(8, File.ReadAllBytes(Path.Combine(folder, "PreviewFailure.lfxp")))), "The preview must play the failing package: " + link.Preview.Error);
                link.Feed(LiberaFxWssPreviewVerification.Playback(9, 8, 1));
                for (var update = 0; update < 60 && link.Preview.Error == null; ++update) link.Feed();
                var error = link.Preview.Error;
                Require(error != null && Report(), "The preview must tell the error: " + error + " " + string.Join("\n", link.Sent));
                for (var update = 0; update < 3; ++update)
                {
                    link.Feed();
                    Require(link.Preview.Error == error && !Report(), "The error is told once: " + link.Preview.Error + " " + string.Join("\n", link.Sent));
                }
                Require(link.Feed(Program(10, good)) && link.Preview.Instance(0).IsPlaying && !Report(), "The next program plays without the error: " + link.Preview.Error);
                link.Feed(Program(11, File.ReadAllBytes(Path.Combine(folder, "PreviewFailureAtStart.lfxp"))));
                Require(link.Preview.Error != null, "A package that fails in its first step is refused.");
                Require(link.Feed(Program(12, good)) && link.Preview.Instance(0).IsPlaying && !Report(), "The program after it plays: " + link.Preview.Error);
            }
        }

        private static void VerifySignalValues(string resultFile)
        {
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_SIGNAL_VALUE_FIXTURE");
            Require(Path.IsPathRooted(fixture ?? "") && File.Exists(fixture),
                "Supply compiler-produced SignalValueGameIo.lfxp.");
            var container = File.ReadAllBytes(Path.ChangeExtension(fixture, ".container"));
            Require(container.Length == 16, "SignalValueGameIo.container must hold 16 GUID bytes.");

            var owner = new GameObject("Signal value acceptance owner");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            LiberaFxEffect component = null;
            var hostEvents = new List<SpawnableHostEvent>();
            var ioEvents = new List<LiberaFxGameIoEvent>();
            try
            {
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(package, bindings) == NativeResult.Ok,
                    "Could not configure the signal value package.");
                component.HostEventReceived += hostEvents.Add;
                component.SignalReceived += ioEvents.Add;
                component.PropertyChanged += ioEvents.Add;
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "Signal value package failed to play: " + component.LastError);

                // Two firings in one frame, each at its own Unity world position (Unity axes = effect axes, metres).
                Require(component.SendSignal("hit", new Vector3(1, 2, 3)) == NativeResult.Ok &&
                    component.SendSignal("hit", new Vector3(4, 5, 6)) == NativeResult.Ok,
                    "Two valued hits in one frame were rejected.");
                NextFrame(component);
                var spawned = hostEvents.Where(item => item.Kind == 1 && item.ContainerId.SequenceEqual(container))
                    .Select(item => item.InstanceId).ToArray();
                Require(spawned.Length == 2, "Each valued hit must spawn one instance.");
                Require(component.SendSignal("hit") == NativeResult.InvalidValueType &&
                    component.SendSignal("hit", new double[] { 1, 2 }) == NativeResult.InvalidValueType &&
                    component.SendSignal("plain", 1f) == NativeResult.InvalidValueType,
                    "A valued signal must take exactly its value and a plain one none.");

                ioEvents.Clear();
                Require(component.SendSignal("ping", 1.5f) == NativeResult.Ok &&
                    component.SendSignal("ping", 2.5f) == NativeResult.Ok, "Valued pings were rejected.");
                Require(ioEvents.Count == 0, "Output Signals came inside the calls that caused them."); // #290
                NextFrame(component);
                var pongs = ioEvents.Where(item => item.Name == "pong").ToArray();
                Require(pongs.Length == 2 && pongs[0].Width == 1 && pongs[0].Values[0] == 1.5 &&
                    pongs[1].Values[0] == 2.5, "pong must carry each firing's value in order.");

                var expected = new[] { new double[] { 1, 2, 3 }, new double[] { 4, 5, 6 } };
                for (var index = 0; index < 2; ++index)
                {
                    Require(component.GetInstanceTarget(container, spawned[index], out var generation) == NativeResult.Ok,
                        "Could not target a spawned instance.");
                    ioEvents.Clear();
                    Require(component.FireInstanceSignal(generation, container, spawned[index], "report") == NativeResult.Ok,
                        "Instance report was rejected.");
                    NextFrame(component);
                    var where = ioEvents.Where(item => item.Name == "where").ToArray();
                    Require(where.Length == 1 && where[0].Width == 3 && where[0].InstanceId == spawned[index] &&
                        where[0].Values.Take(3).SequenceEqual(expected[index]),
                        "Each instance must keep its own firing's position.");
                    ioEvents.Clear();
                    Require(component.FireInstanceSignal(generation, container, spawned[index], "kick",
                        new double[] { 7 + index }) == NativeResult.Ok, "Instance kick with a value was rejected.");
                    NextFrame(component);
                    var kicked = ioEvents.Where(item => item.Name == "kicked").ToArray();
                    Require(kicked.Length == 1 && kicked[0].Values[0] == 7 + index,
                        "An Instance Output Signal must carry its own firing's value.");
                }

                // #263: firings past the per-frame limit are dropped and counted; the preview's "statistics" message
                // carries the count and the limit (the LIBERA FX editor shows them as a warning).
                var before = LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 7);
                Require(before != null && before.StartsWith("{\"type\":\"statistics\",\"programSequence\":7,\"counters\":{") &&
                    !before.Contains("signalValueRejects") && before.Contains(",\"limits\":{\"signalValuesPerFrame\":256},\"effects\":[{\"signals\":["),
                    "Before any drop the statistics message has no signalValueRejects and the default limit of 256: " + before);
                Require(Occurrences(before, "\"count\":2}") == 3 && Occurrences(before, "\"count\":") == 3, "#352: pong and where were sent twice, kicked too: " + before);
                var rejected = 0;
                for (var index = 0; index < 1000; ++index)
                    if (component.SendSignal("ping", 1f) != NativeResult.Ok) ++rejected;
                var statistics = LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { component }), 7);
                Require(rejected > 0 && statistics != null && (statistics.Contains("\"signalValueRejects\":" + rejected + ",") ||
                    statistics.Contains("\"signalValueRejects\":" + rejected + "}")),
                    "The statistics message must count the " + rejected + " dropped firings: " + statistics);

                Require(component.Stop() == NativeResult.Ok, "Signal value cleanup Stop failed.");
                VerifyPreviewFailure(Path.GetDirectoryName(fixture));
                VerifyPreviewAfterFailure(Path.GetDirectoryName(fixture), File.ReadAllBytes(fixture));
                File.WriteAllText(Path.Combine(ProjectRoot, resultFile),
                    "PASS: two valued firings per frame; pong values; per-instance where/kicked values; validation; preview statistics\n");
                Debug.Log("PASS source-batch signal value acceptance.");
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
