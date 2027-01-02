using System;
using System.Buffers.Binary;
using System.IO;
using System.Linq;
using System.Text;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #145 desktop preview (LiberaFxUnityWssPreview), driven with the editor's frames through Core's live preview library
    // (LiberaFxTestPreviewLink):
    // - the tier sent before a program is in effect for the first spawns (AuthoredQuality fails with no tier);
    // - Editor Send is a control frame outside the frame sequence: Playback after it builds on the Program, and a
    //   Playback that does not fit asks the editor once for a fresh program;
    // - a package that is none ends the effect and not the connection;
    // - the tier belongs to the preview's effect only: a normal component keeps the project's mapping, during the
    //   preview and after it.
    public static class LiberaFxWssPreviewVerification
    {
        [Serializable] private sealed class QualityIds { public string quality; }

        public static void Run()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_QUALITY_FIXTURE_DIR");
            Require(Path.IsPathRooted(directory ?? ""), "Set LIBERAFX_QUALITY_FIXTURE_DIR to the compiler-produced quality fixtures.");
            var ids = JsonUtility.FromJson<QualityIds>(File.ReadAllText(Path.Combine(directory, "AuthoredQuality.json")));
            var package = File.ReadAllBytes(Path.Combine(directory, "AuthoredQuality.lfxp"));
            SignalsKeepTheirIds();
            using (var link = new LiberaFxTestPreviewLink())
            {
                var preview = link.Preview;
                Require(link.Sent.Count == 1 && link.Sent[0].Contains("\"capabilities\":[\"unityPackagePreview\",\"assets\",\"resourceIdentity\",\"previewPictureSequence\",\"statistics\"]"),
                    "The greeting does not say what this preview takes: " + string.Join(" ", link.Sent));
                Require(link.Feed(Control("{\"type\":\"preview_quality\",\"tier\":2}")) && preview.QualityTier == 2,
                    "The preview did not keep the tier sent before its program.");
                Require(link.Feed(Program(1, package)) && link.Acknowledged(1), "The preview did not play the program: " + link.Live.StatusText);
                var effect = preview.PreviewObject.GetComponent<LiberaFxEffect>();
                Require(effect.PreviewQualityTier == 2, "The preview's effect did not take the tier.");
                Require(Quality(effect, ids) == 1, "The first spawns did not run at the tier sent before the program (High).");
                Require(NormalComponentQuality(package, ids) == 0,
                    "A normal component took the preview's tier instead of its project mapping (Low).");

                Require(link.Feed(Playback(3, 1, 0.05)) && !link.AskedForPackage, "Playback did not build on the program.");
                Require(link.Feed(Playback(5, 4, 0.1)) && link.AskedForPackage && link.Feed(Playback(6, 5, 0.1)) && !link.AskedForPackage,
                    "A Playback that does not fit must ask for a fresh program once.");
                Require(link.Feed(Program(7, package)) && link.Acknowledged(7) && link.Feed(Playback(8, 7, 0.05)) && !link.AskedForPackage,
                    "A fresh program did not resume the preview.");

                // A package that is none ends the effect and not the connection; the next one plays again.
                Require(!link.Feed(Program(9, new byte[] { 1, 2, 3 })) && !link.Acknowledged(9) && !preview.PreviewObject &&
                    link.Live.CurrentState == LiberaFxLivePreview.State.Connected && link.Live.StatusText.Contains("could not apply the package"),
                    "A broken package: " + link.Live.StatusText);
                Require(link.Feed(Playback(10, 9, 0.1)) == false && !link.AskedForPackage, "A broken package must not be asked for again.");
                Require(link.Feed(Program(11, package)) && link.Acknowledged(11) && link.Feed(Playback(12, 11, 0.05)), "The preview did not recover.");

                // #179 preview motion: three owner matrices -> three instances of the same package at the same time,
                // each placed by its own matrix (row-major, column vectors; the second turned a quarter around Y).
                var moved = new double[] { 1, 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
                var turned = new double[] { 0, 0, 1, 2, 0, 1, 0, 0.5, -1, 0, 0, -3, 0, 0, 0, 1 };
                var matrices = string.Join(",", moved.Concat(turned).Concat(moved).Select(lane => lane.ToString(System.Globalization.CultureInfo.InvariantCulture)));
                Require(link.Feed(Control("{\"type\":\"preview_motion\",\"matrices\":[" + matrices + "]}")) &&
                    preview.InstanceCount == 3, "Three preview matrices did not give three instances.");
                Require(Enumerable.Range(0, 3).All(index => Math.Abs(preview.Instance(index).EffectTime - preview.Instance(0).EffectTime) < 1e-6) &&
                    preview.Instance(1).EffectTime > 0.04, "The instances do not play at the preview time.");
                var placed = preview.Instance(1).transform;
                Require(Vector3.Distance(preview.Instance(0).transform.localPosition, new Vector3(-1, 0, 0)) < 1e-5 &&
                    Vector3.Distance(placed.localPosition, new Vector3(2, 0.5f, -3)) < 1e-5 &&
                    Vector3.Distance(placed.forward, Vector3.right) < 1e-5,
                    "Every instance did not get its own matrix (position and rotation).");
                Require(link.Feed(Playback(13, 12, 0.1)) &&
                    Enumerable.Range(0, 3).All(index => Math.Abs(preview.Instance(index).EffectTime - 0.1) < 1e-6),
                    "The instances did not follow the editor time.");
                Require(link.Feed(Control("{\"type\":\"preview_motion\",\"matrices\":[" +
                    string.Join(",", moved.Select(lane => lane.ToString(System.Globalization.CultureInfo.InvariantCulture))) + "]}")) &&
                    preview.InstanceCount == 1, "One matrix did not remove the copies.");
                Require(!link.Feed(Control("{\"type\":\"preview_motion\",\"matrices\":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,1,1]}")) &&
                    link.Live.LastProblem == LiberaFxLivePreview.Problem.BadMessage && !preview.PreviewObject,
                    "A matrix whose last row is not 0 0 0 1 must end the connection.");
            }
            Require(NormalComponentQuality(package, ids) == 0,
                "After the preview closed, a normal component still ran at the preview's tier.");
            PreviewCopiesShareWorldFields();
            WarmupKeepsTheEditorTime();
            EachStateIsAFrame(package);
            Debug.Log("PASS WssPreview: tier before program, resync once, a broken package leaves the connection, tier per preview, " +
                "preview motion instances sharing World Fields, Effect Warmup.");
        }

        // #419 an Effect Warmup (warmup.lfxp: 3.5 s) lies before the editor's time: the preview goes on from its first frame, forwards
        // and after going back.
        private static void WarmupKeepsTheEditorTime()
        {
            var package = File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES"), "warmup.lfxp"));
            using (var link = new LiberaFxTestPreviewLink())
            {
                var preview = link.Preview;
                Require(link.Feed(Program(1, package)), "The preview with a Warmup did not play: " + link.Live.StatusText);
                ulong sequence = 1;
                foreach (var time in new[] { 0.05, 0.1, 0.3, 0.2 })
                {
                    Require(link.Feed(Playback(++sequence, sequence - 1, time)), $"The preview with a Warmup did not follow to {time}.");
                    CatchUp(preview);
                    Require(Math.Abs(preview.Instance(0).EffectTime - 3.5 - time) < 1e-6,
                        $"With a Warmup of 3.5 s the preview shows {preview.Instance(0).EffectTime} at {time}.");
                }
            }
        }

        // #647 two states of the editor that come in one frame of Unity are two steps, also at the end of a long way; a pause stays.
        private static void EachStateIsAFrame(byte[] package)
        {
            using (var link = new LiberaFxTestPreviewLink())
            {
                var preview = link.Preview;
                Require(link.Feed(Program(1, package)) && link.Feed(Playback(2, 1, 2.01), Playback(3, 2, 2.015)), "The states: " + link.Live.StatusText);
                CatchUp(preview);
                var effect = preview.Instance(0);
                Require(effect.PlayingHost.GetTimeSnapshot(out var clock) == NativeResult.Ok && Math.Abs(effect.EffectTime - 2.015) < 1e-6 &&
                    Math.Abs(clock.realDelta - 0.005) < 1e-6, $"States at 2.01 and 2.015 s: at {effect.EffectTime} s after a step of {clock.realDelta} s.");
                Require(link.Feed(Frame(2, 4, 3, 2.015, 1, 0, Array.Empty<byte>())) && link.Feed() && link.Feed() &&
                    Math.Abs(effect.EffectTime - 2.015) < 1e-6, $"Paused at 2.015 s the preview shows {effect.EffectTime}.");
            }
        }

        // #179 the copies are real instances: they write and read World Fields together, like game instances.
        // preview-wind.lfxp (--world-field-fixtures) publishes an always-on box of wind (+y at 3, half size 10 m) tagged
        // Libera.Wind, and its Leaf particles read every Libera.Wind Field, their own effect's included: one instance
        // reads 3, two instances 2 m apart read both winds (6) in each instance.
        private static void PreviewCopiesShareWorldFields()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
            Require(Path.IsPathRooted(directory ?? ""), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES to the compiler-produced World Field fixtures.");
            var package = File.ReadAllBytes(Path.Combine(directory, "preview-wind.lfxp"));
            var leaf = new NativeSignal(File.ReadAllText(Path.Combine(directory, "preview-wind.txt")).Trim()).Id;
            using (var link = new LiberaFxTestPreviewLink())
            {
                var preview = link.Preview;
                Require(link.Feed(Program(1, package)), "The wind preview did not play: " + link.Live.StatusText);
                Require(link.Feed(Playback(2, 1, 0.1)), "The wind preview did not follow the editor time.");
                CatchUp(preview);
                var alone = WindY(preview.Instance(0), leaf);
                Debug.Log("OBS WssPreview wind, one instance: " + alone);
                Require(Math.Abs(alone - 3) < 1e-5, "One instance reads " + alone + ", not its own wind (3).");
                var apart = new double[] { 1, 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
                Require(link.Feed(Control("{\"type\":\"preview_motion\",\"matrices\":[" +
                    string.Join(",", apart.Select(lane => lane.ToString(System.Globalization.CultureInfo.InvariantCulture))) + "]}")) &&
                    preview.InstanceCount == 2, "Two preview matrices did not give two instances.");
                CatchUp(preview);
                var first = WindY(preview.Instance(0), leaf);
                var second = WindY(preview.Instance(1), leaf);
                Debug.Log("OBS WssPreview wind, two instances: " + first + " / " + second + ", shared frames of " +
                    preview.Instance(0).LastSimulationBatchSize + " / " + preview.Instance(1).LastSimulationBatchSize);
                Require(Math.Abs(preview.Instance(0).EffectTime - 0.1) < 1e-6 && Math.Abs(preview.Instance(1).EffectTime - 0.1) < 1e-6,
                    "The two instances do not play at the preview time.");
                Require(preview.Instance(0).LastSimulationBatchSize == 2 && preview.Instance(1).LastSimulationBatchSize == 2,
                    "The two instances did not step in one shared frame.");
                Require(Math.Abs(first - 6) < 1e-5 && Math.Abs(second - 6) < 1e-5,
                    "Two instances read " + first + " / " + second + ", not both winds (6).");
            }
        }

        // Editor Send: the ids reach the effect as they were sent, in their order.
        private static void SignalsKeepTheirIds()
        {
            var effect = new LiberaFxTestPreviewLink.StandIn();
            using (var link = new LiberaFxTestPreviewLink(effect))
            {
                const string first = "00112233-4455-6677-8899-aabbccddeeff", second = "ffeeddcc-bbaa-9988-7766-554433221100";
                Require(link.Feed(Program(1, new byte[] { 1 }), Control("{\"type\":\"unity_preview_signals\",\"sequence\":\"2\",\"timeSeconds\":0.1," +
                    "\"baseSequence\":\"0\",\"requests\":[{\"sequence\":\"1\",\"nodeId\":\"" + first + "\"},{\"sequence\":\"2\",\"nodeId\":\"" + second + "\"}]}"), Playback(2, 1, 0.1)) && !link.AskedForPackage, "Editor Send broke the connection.");
                Require(string.Join(" ", effect.Signals) == first + " " + second, "Editor Send fired " + string.Join(" ", effect.Signals));
            }
        }

        // The preview catches up a few milliseconds a frame; a cold batch run may need more frames.
        private static void CatchUp(LiberaFxUnityWssPreview preview)
        {
            for (var frame = 0; frame < 100 && preview.IsSeeking; ++frame) preview.StepTowardTarget();
        }

        // The wind (force y) the Leaf particle 1 of an instance recorded in its colour (g).
        private static double WindY(LiberaFxEffect instance, byte[] leaf)
        {
            Require(instance.InspectCpuParticleCount(leaf, out var count) == NativeResult.Ok, "Read the Leaf particle count: " + instance.LastError);
            for (var index = 0u; index < count; ++index)
                if (instance.InspectCpuParticle(leaf, index, out var particle) == NativeResult.Ok && particle.id == 1)
                    return particle.ColorG;
            throw new InvalidOperationException("Leaf particle 1 is not alive.");
        }

        private static double Quality(LiberaFxEffect component, QualityIds ids)
        {
            Require(component.ReadRootValue(ids.quality, out var value) == NativeResult.Ok, component.LastError);
            return value.X;
        }

        // A component beside the preview while the game's LIBERA FX tier is Low (#146).
        private static double NormalComponentQuality(byte[] bytes, QualityIds ids)
        {
            var previousTier = LiberaFxQuality.Tier;
            LiberaFxQuality.Tier = (int)HostQualityTier.Low;
            var owner = new GameObject("LIBERA FX normal component beside the preview");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            try
            {
                package.SetPackageBytes(bytes);
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(package, bindings) == NativeResult.Ok, component.LastError);
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, component.LastError);
                return Quality(component, ids);
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(package);
                Object.DestroyImmediate(bindings);
                LiberaFxQuality.Tier = previousTier;
            }
        }

        internal static byte[] Control(string json) => Frame(4, 0, 0, 0, 0, 0, Encoding.UTF8.GetBytes(json));

        internal static byte[] Program(ulong sequence, byte[] package)
        {
            var metadata = Encoding.UTF8.GetBytes("null");
            var payload = new byte[8 + metadata.Length + package.Length];
            Encoding.ASCII.GetBytes("LFXU").CopyTo(payload, 0);
            BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(4), metadata.Length);
            metadata.CopyTo(payload, 8);
            package.CopyTo(payload, 8 + metadata.Length);
            return Frame(1, sequence, 0, 0, 1, 1, payload);
        }

        internal static byte[] Playback(ulong sequence, ulong baseSequence, double time) =>
            Frame(2, sequence, baseSequence, time, 1, 1, Array.Empty<byte>());

        // The LFXP preview frame header (48 bytes) the editor writes (CompiledPreviewProtocol).
        private static byte[] Frame(ushort kind, ulong sequence, ulong baseSequence, double time, double rate, uint flags,
            byte[] payload)
        {
            var bytes = new byte[48 + payload.Length];
            Encoding.ASCII.GetBytes("LFXP").CopyTo(bytes, 0);
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), kind);
            BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(8), sequence);
            BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(16), baseSequence);
            BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(24), BitConverter.DoubleToInt64Bits(time));
            BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(32), BitConverter.DoubleToInt64Bits(rate));
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(40), flags);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(44), (uint)payload.Length);
            payload.CopyTo(bytes, 48);
            return bytes;
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
