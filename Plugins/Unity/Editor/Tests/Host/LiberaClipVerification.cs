#if LIBERA_UNITY_TIMELINE
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using LiberaFx.Unity.Timeline;
using UnityEditor;
using UnityEngine;
using UnityEngine.Playables;
using UnityEngine.Timeline;

namespace LiberaFx.Unity.Editor
{
    /// <summary>A clip as a project writes one: it hears the start and the reason of the end.</summary>
    internal sealed class LiberaClipTestClip : LiberaFxEffectClip
    {
        internal static readonly List<LiberaFxClipEnd> Ends = new List<LiberaFxClipEnd>();
        internal static readonly List<LiberaFxEffectState> StatesAtEnd = new List<LiberaFxEffectState>();
        internal static int Starts;
        internal static bool EndsItself;

        internal static void Clear()
        {
            Ends.Clear();
            StatesAtEnd.Clear();
            Starts = 0;
            EndsItself = false;
        }

        protected override void OnEffectStarted(LiberaFxEffect effect) => ++Starts;

        protected override bool OnEffectEnding(LiberaFxEffect effect, LiberaFxClipEnd end)
        {
            Ends.Add(end);
            StatesAtEnd.Add(effect.State);
            return EndsItself;
        }
    }

    /// <summary>
    /// #370 (docs/design/clips.md §4): a Timeline plays and ends an effect. For each way a clip can end: how often it began
    /// and ended, the reason and the progress the project's function gets, and that the effect fades out afterwards. The same
    /// table as Godot's clip_smoke and Unreal's Libera.Runtime.Clips. Also an Animation Event, and the picture of a time
    /// outside Play Mode. Fixture: finish-cpu-rockets.lfxp (8 CPU rockets with sparks, and particles of 2 s) in the folder
    /// LIBERAFX_UNITY_FINISH_FIXTURES. The clip lies at 0.2 to 0.8 s of a Timeline of 1.2 s.
    /// Run LiberaFx.Unity.Editor.LiberaClipVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaClipVerification
    {
        const string Key = "LiberaClipVerification.Active";
        const double From = 0.2, To = 0.8, All = 1.2, Warmup = 3.5;
        static byte[] rockets, library, warmed;
        static LiberaFxEffectAsset asset;
        static LiberaFxEffect effect;
        static PlayableDirector director;
        static LiberaClipTestClip clip;
        static IEnumerator script;
        static int lastFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "clip-verification.txt");

        static LiberaClipVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try
            {
                Load();
                OutsidePlayMode();
                script = DirectorGoes();
                EditorApplication.update += NextOutside;
            }
            catch (Exception error) { End(error); }
        }

        static void NextOutside()
        {
            try { if (script.MoveNext()) return; }
            catch (Exception error) { EditorApplication.update -= NextOutside; End(error); return; }
            EditorApplication.update -= NextOutside;
            SessionState.SetString(Key + ".Report", report);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Load()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FINISH_FIXTURES");
            Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_FINISH_FIXTURES.");
            rockets = File.ReadAllBytes(Path.Combine(directory, "finish-cpu-rockets.lfxp"));
            library = File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES"), "gpu-point-set-library-soft.lfxp"));
            warmed = File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES"), "warmup.lfxp"));
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Load();
                report = SessionState.GetString(Key + ".Report", "");
                Time.captureFramerate = 60;
                script = Script();
                lastFrame = Time.frameCount;
                EditorApplication.update += Next;
            }
            catch (Exception error) { End(error); }
        }

        static void Next()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                if (script.MoveNext()) return;
                EditorApplication.update -= Next;
                File.WriteAllText(ResultPath, report + "PASS: Unity clips: a Timeline plays and ends the effect, and the project hears why\n");
                End(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; End(error); }
        }

        static IEnumerator Script()
        {
            var rows = new (string what, Action act, LiberaFxClipEndReason reason, float progress)[]
            {
                ("the clip ends", () => { }, LiberaFxClipEndReason.ReachedEnd, 1),
                ("stop", () => director.Stop(), LiberaFxClipEndReason.Interrupted, 0.5f),
                ("a jump past the clip", () => director.time = 1, LiberaFxClipEndReason.Jumped, 0.5f),
                ("a jump before the clip", () => director.time = 0, LiberaFxClipEndReason.Jumped, 0.5f),
                ("a jump inside the clip", () => director.time = 0.7, LiberaFxClipEndReason.ReachedEnd, 1),
                ("the director is destroyed", () => UnityEngine.Object.Destroy(director.gameObject), LiberaFxClipEndReason.OwnerGone, 0.5f)
            };
            foreach (var row in rows)
            {
                Build(From, To, All);
                director.Play();
                foreach (var wait in Middle(row.what)) yield return wait;
                row.act();
                for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
                Ended(row.what, row.reason, row.progress);
                if (row.what == "a jump before the clip")
                {
                    for (var frame = 0; frame < 20 && LiberaClipTestClip.Starts < 2; ++frame) yield return null;
                    Require(LiberaClipTestClip.Starts == 2 && effect.State == LiberaFxEffectState.Playing && effect.EffectTime < 0.1,
                        "The clip begins again from its start, also while the last one fades: " + effect.State + " at " + effect.EffectTime);
                }
                Clear();
                yield return null;
            }

            // The clip ends with the Timeline.
            Build(From, To, To);
            director.Play();
            for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
            Ended("the Timeline ends with the clip", LiberaFxClipEndReason.ReachedEnd, 1);
            Clear();
            yield return null;

            // A looped Timeline plays the clip in each round.
            Build(From, To, To);
            director.extrapolationMode = DirectorWrapMode.Loop;
            director.Play();
            for (var frame = 0; frame < 200 && LiberaClipTestClip.Ends.Count < 3; ++frame) yield return null;
            Require(LiberaClipTestClip.Ends.Count == 3 && LiberaClipTestClip.Ends.All(end => end.Reason == LiberaFxClipEndReason.ReachedEnd),
                "A loop plays the clip in each round: " + Told());
            Clear();
            yield return null;

            foreach (var wait in LongLoops()) yield return wait;
            foreach (var wait in SeedsInPlay()) yield return wait;

            // A paused director pauses the effect; it ends neither the clip nor the effect. A disabled one is paused too.
            foreach (var disabled in new[] { false, true })
            {
                var what = disabled ? "the director is disabled and on again" : "a pause and on again";
                Build(From, To, All);
                director.Play();
                foreach (var wait in Middle(what)) yield return wait;
                if (disabled) director.enabled = false;
                else director.Pause();
                yield return null;
                var held = effect.EffectTime;
                for (var frame = 0; frame < 20; ++frame) yield return null;
                Require(LiberaClipTestClip.Ends.Count == 0 && effect.IsPaused && effect.EffectTime == held, what + ": the effect stands: " + Told());
                if (disabled) director.enabled = true;
                director.Resume();
                for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
                Ended(what, LiberaFxClipEndReason.ReachedEnd, 1);
                Clear();
                yield return null;
            }

            // A hit-stop: the director's speed is 0 for a while. The clip does not end, and the effect plays on.
            Build(From, To, All);
            director.Play();
            foreach (var wait in Middle("speed 0 and on again")) yield return wait;
            director.playableGraph.GetRootPlayable(0).SetSpeed(0);
            var before = effect.EffectTime;
            for (var frame = 0; frame < 30; ++frame) yield return null;
            Require(LiberaClipTestClip.Ends.Count == 0 && effect.State == LiberaFxEffectState.Playing && !effect.IsPaused && effect.EffectTime > before,
                "speed 0: the effect plays on: " + Told());
            director.playableGraph.GetRootPlayable(0).SetSpeed(1);
            for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
            Ended("speed 0 and on again", LiberaFxClipEndReason.ReachedEnd, 1);
            Clear();
            yield return null;

            // The effect goes: the clip ends once, and nothing fails.
            Build(From, To, All);
            director.Play();
            foreach (var wait in Middle("the effect is destroyed")) yield return wait;
            UnityEngine.Object.Destroy(effect.gameObject);
            for (var frame = 0; frame < 60; ++frame) yield return null;
            Clear();
            yield return null;

            // Remove at once, and a project's function that ends the effect itself.
            foreach (var own in new[] { false, true })
            {
                Build(From, To, All);
                clip.RemoveAtOnce = true;
                LiberaClipTestClip.EndsItself = own;
                director.Play();
                for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
                Require(effect.State == (own ? LiberaFxEffectState.Playing : LiberaFxEffectState.Idle), "Remove at once " + own + ": " + effect.State);
                Clear();
                yield return null;
            }

            // The clip's own effect plays, and the component keeps its own.
            Build(From, To, All);
            clip.Package = asset;
            effect.Package = null;
            director.Play();
            foreach (var wait in Middle("the clip's own effect")) yield return wait;
            Require(effect.Package == null, "The component keeps its own effect.");
            Clear();
            yield return null;

            // Also when the clip's effect does not start at once: it waits for a library that is not bound. The component keeps its own effect all the time.
            foreach (var waits in new[] { false, true })
            {
                Build(From, To, All);
                clip.Package = Package(waits ? library : rockets);
                var own = effect.Package;
                director.Play();
                for (var frame = 0; frame < 60 && LiberaClipTestClip.Starts == 0; ++frame) yield return null;
                Require(LiberaClipTestClip.Starts == 1 && effect.WaitsForLibraries == waits && effect.Package == own,
                    $"library {waits}: the component's effect in the clip: {effect.State}, {(effect.Package == own ? "own" : "the clip's")} {effect.LastError}");
                for (var frame = 0; frame < 90 && LiberaClipTestClip.Ends.Count == 0; ++frame) yield return null;
                Require(LiberaClipTestClip.Ends.Count == 1 && effect.Package == own, $"library {waits}: the component has its own effect after the clip.");
                Clear();
                yield return null;
            }

            // Animation Events call the component: no class of ours is needed.
            Build(From, To, All);
            var animated = effect.gameObject.AddComponent<Animation>();
            var motion = new AnimationClip { legacy = true, name = "motion" };
            motion.SetCurve("", typeof(Transform), "localPosition.x", AnimationCurve.Linear(0, 0, 1, 1));
            motion.AddEvent(new AnimationEvent { functionName = "Play", time = 0.1f });
            motion.AddEvent(new AnimationEvent { functionName = "Finish", time = 0.5f });
            animated.AddClip(motion, "motion");
            animated.Play("motion");
            for (var frame = 0; frame < 15; ++frame) yield return null;
            report += $"Animation Event Play: {effect.State}\n";
            Require(effect.State == LiberaFxEffectState.Playing, "An Animation Event plays the effect: " + effect.State);
            for (var frame = 0; frame < 30; ++frame) yield return null;
            report += $"Animation Event Finish: {effect.State}\n";
            Require(effect.State == LiberaFxEffectState.Ending, "An Animation Event finishes the effect: " + effect.State);
            Clear();
        }

        // #456: a looped Timeline with frames of 0.25 s, which jump over the start or the end of the clip, or over the end of the
        // loop. One start and one end in each round that has a frame inside the clip. The engine skips a clip between two frames.
        static IEnumerable LongLoops()
        {
            var rows = new (string what, double from, double to)[]
            {
                ("inside", 0.3, 0.8), ("shorter than a frame", 0.45, 0.6), ("to the end of the loop", 0.6, All), ("from its start", 0, 0.4)
            };
            foreach (var (what, from, to) in rows)
            {
                Build(from, to, All);
                Time.captureFramerate = 4;
                director.extrapolationMode = DirectorWrapMode.Loop;
                director.Play();
                var (wanted, rounds, was, before) = (0, 0, false, -1.0);
                while (rounds < 6)
                {
                    yield return null;
                    var time = director.time;
                    if (time < before) ++rounds;
                    var inside = time >= from && time < to;
                    if (inside && !was) ++wanted;
                    (was, before) = (inside, time);
                    Require(LiberaClipTestClip.Starts - LiberaClipTestClip.Ends.Count == (inside ? 1 : 0), $"A long loop, {what}, at {time}: {Told()}");
                }
                report += $"A loop with long frames, {what}: {Told()}\n";
                Require(wanted > 1 && LiberaClipTestClip.Starts == wanted, $"A long loop, {what}: wanted {wanted} starts, got {Told()}");
                director.Stop();
                yield return null;
                yield return null;
                Require(LiberaClipTestClip.Ends.Count == LiberaClipTestClip.Starts && effect.State != LiberaFxEffectState.Playing,
                    $"A long loop, {what}: nothing plays on: {Told()}, {effect.State}");
                Require(LiberaClipTestClip.Ends.Take(LiberaClipTestClip.Ends.Count - 1).All(end => end.Reason == LiberaFxClipEndReason.ReachedEnd),
                    $"A long loop, {what}: each round ends at the end of the clip: {Told()}");
                Time.captureFramerate = 60;
                Clear();
                yield return null;
            }
        }

        // The effect of a file, with another setting of where its seed comes from (the header flags of LbSpawnablePackage.h).
        static LiberaFxEffectAsset Seeded(string source)
        {
            var bytes = (byte[])rockets.Clone();
            if (source == "shared") { bytes[21] |= 0x80; bytes[22] |= 2; }
            if (source == "truly random") bytes[22] |= 1;
            return Package(bytes);
        }

        // #453: the clip's effect follows its own Use Seed (#416), not that of the component's effect. A game that starts from the
        // seed 5 gives the numbers that every engine gives.
        static IEnumerable SeedsInPlay()
        {
            var rows = new (string source, string component, uint[] seeds)[]
            {
                ("own", "shared", new uint[] { 0, 0 }),
                ("shared", "own", new uint[] { 0xe6b4526e, 0xb8b7745a }),
                ("truly random", "shared", new uint[] { 0x1912aa83 })
            };
            foreach (var (source, component, seeds) in rows)
            {
                Build(From, To, To);
                effect.Package = Seeded(component);
                clip.Package = Seeded(source);
                LiberaFxRandom.RepeatEverything = source == "truly random";
                LiberaFxRandom.SetGameSeed(5);
                director.extrapolationMode = DirectorWrapMode.Loop;
                director.Play();
                for (var round = 0; round < seeds.Length; ++round)
                {
                    for (var frame = 0; frame < 90 && LiberaClipTestClip.Starts <= round; ++frame) yield return null;
                    Require(LiberaClipTestClip.Starts == round + 1 && effect.InstanceSeed == seeds[round],
                        $"The seed of a clip, {source}, play {round + 1}: {effect.InstanceSeed:x}, wanted {seeds[round]:x}");
                }
                LiberaFxRandom.RepeatEverything = false;
                Clear();
                yield return null;
            }
            report += "The clip's effect follows its own Use Seed\n";
        }

        // Outside Play Mode nothing comes from the game: a shared seed is 0 there (docs/design/game-seed.md). Also after going back.
        static void SeedsOutside()
        {
            LiberaFxRandom.SetGameSeed(5);
            var state = LiberaFxRandom.State;
            foreach (var source in new[] { "own", "shared", "truly random" })
            {
                Build(From, To, All);
                effect.Package = Seeded(source == "own" ? "shared" : "own");
                clip.Package = Seeded(source);
                director.RebuildGraph();
                foreach (var time in new[] { 0.6, 0.3, 0.6 })
                {
                    Shown(time);
                    Require(effect.InstanceSeed != 0 == (source == "truly random"), $"The preview's seed, {source}, at {time}: {effect.InstanceSeed:x}");
                }
                Clear();
            }
            Require(LiberaFxRandom.State.Equals(state), "The preview takes no seed from the game: " + LiberaFxRandom.State);
            report += "Outside Play Mode: the clip's effect follows its own Use Seed\n";
        }

        static IEnumerable Middle(string what)
        {
            for (var frame = 0; frame < 60 && director.time < 0.5; ++frame) yield return null;
            Require(LiberaClipTestClip.Starts == 1 && LiberaClipTestClip.Ends.Count == 0 && effect.State == LiberaFxEffectState.Playing,
                what + ": the effect plays in the clip: " + Told() + ", " + effect.State + " " + effect.LastError);
        }

        static void Ended(string what, LiberaFxClipEndReason reason, float progress)
        {
            report += what + ": " + Told() + "\n";
            Require(LiberaClipTestClip.Starts == 1 && LiberaClipTestClip.Ends.Count == 1 && LiberaClipTestClip.Ends[0].Reason == reason &&
                Mathf.Abs(LiberaClipTestClip.Ends[0].Progress - progress) < 0.06f, $"{what}: wanted {reason} at {progress}, got {Told()}");
            Require(LiberaClipTestClip.StatesAtEnd[0] == LiberaFxEffectState.Playing && effect.State == LiberaFxEffectState.Ending,
                $"{what}: the effect plays until then and fades out: {LiberaClipTestClip.StatesAtEnd[0]}, {effect.State}");
        }

        static string Told() => LiberaClipTestClip.Starts + " starts, ends " +
            string.Join(", ", LiberaClipTestClip.Ends.Select(end => end.Reason + " at " + end.Progress.ToString("0.00")));

        // The same time gives the same particles, whichever way the time was reached.
        static void OutsidePlayMode()
        {
            Build(From, To, All);
            director.RebuildGraph();
            var wanted = Shown(0.6);
            Require(wanted.Length > 0 && Math.Abs(effect.EffectTime - 0.4) < 1e-3, $"Outside Play Mode the clip shows its time: {wanted.Length} particles at {effect.EffectTime}");
            Require(Shown(0.3).Length > 0 && Math.Abs(effect.EffectTime - 0.1) < 1e-3, "Going back shows the earlier time: " + effect.EffectTime);
            var again = Shown(0.6);
            Require(again.Length == wanted.Length && again.Zip(wanted, (a, b) => Vector3.Distance(a, b)).Max() < 1e-4f, "The same time shows the same particles again.");
            Shown(1);
            Require(effect.State == LiberaFxEffectState.Idle, "Behind the clip nothing is shown: " + effect.State);
            Shown(0.6);
            // As the Timeline window ends its preview: the graph goes only with the pending changes.
            director.Stop();
            typeof(PlayableDirector).GetMethod("ProcessPendingGraphChanges", System.Reflection.BindingFlags.Instance |
                System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic).Invoke(director, null);
            Require(effect.State == LiberaFxEffectState.Idle && LiberaClipTestClip.Starts == 0 && LiberaClipTestClip.Ends.Count == 0,
                "The preview leaves nothing behind and calls none of the project's functions: " + effect.State + ", " + Told());
            report += "Outside Play Mode: the picture follows the time\n";
            Clear();

            // The times of the clip are the director's. The effect shows the time it has then in the game.
            foreach (var scale in new[] { 0.5, 3 })
            {
                Build(From, To, All);
                effect.TimeScale = scale;
                director.RebuildGraph();
                foreach (var time in new[] { 0.3, 0.32, 0.6, 0.4 })
                {
                    Shown(time);
                    Require(Math.Abs(effect.EffectTime - (time - From) * scale) < 1e-3, $"Time Scale {scale}: at {time} the effect shows {effect.EffectTime}");
                }
                Clear();
            }

            // An Effect Warmup of 3.5 s (#419) lies before the clip's time: it neither stops the picture nor starts it again.
            Build(From, To, All);
            clip.Package = Package(warmed);
            director.RebuildGraph();
            foreach (var time in new[] { 0.3, 0.32, 0.6, 0.4 })
            {
                Shown(time);
                Require(Math.Abs(effect.EffectTime - Warmup - (time - From)) < 1e-3 && effect.State == LiberaFxEffectState.Playing,
                    $"With a Warmup: at {time} the effect shows {effect.EffectTime}, {effect.State} {effect.LastError}");
            }
            Clear();

            // The clip's own effect is shown too, and is never the component's, which would be
            // saved with the scene, also not while it waits for a library.
            foreach (var waits in new[] { false, true })
            {
                Build(From, To, All);
                clip.Package = Package(waits ? library : rockets);
                var own = effect.Package;
                director.RebuildGraph();
                Shown(0.5);
                Require(effect.WaitsForLibraries == waits && effect.Package == own,
                    $"library {waits}: the component's effect in the preview: {effect.State}, {(effect.Package == own ? "own" : "the clip's")} {effect.LastError}");
                Require(waits || effect.State == LiberaFxEffectState.Playing && Math.Abs(effect.EffectTime - 0.3) < 1e-3,
                    $"The clip's own effect shows its time: {effect.State} at {effect.EffectTime} {effect.LastError}");
                Shown(1);
                Require(effect.Package == own, $"library {waits}: the component has its own effect after the preview.");
                Shown(0.5);
                UnityEngine.Object.DestroyImmediate(director.gameObject);
                Require(effect.Package == own, $"library {waits}: also when the director goes.");
                Clear();
            }
            SeedsOutside();
            report += "Outside Play Mode: Time Scale, Warmup and the component's own effect\n";
        }

        // A director that goes ends its preview. Its graph goes with it, but not in the same call.
        static IEnumerator DirectorGoes()
        {
            foreach (var waits in new[] { false, true })
            {
                Build(From, To, All);
                clip.Package = Package(waits ? library : rockets);
                director.RebuildGraph();
                Shown(0.5);
                UnityEngine.Object.DestroyImmediate(director.gameObject);
                var updates = 0;
                for (; updates < 30 && (effect.State != LiberaFxEffectState.Idle || effect.WaitsForLibraries); ++updates) yield return null;
                report += $"Outside Play Mode, library {waits}: {effect.State} {updates} editor updates after the director went\n";
                Require(effect.State == LiberaFxEffectState.Idle && !effect.WaitsForLibraries,
                    $"library {waits}: a director that goes ends its preview: {effect.State} after {updates} editor updates.");
                Clear();
            }
        }

        static Vector3[] Shown(double time)
        {
            director.time = time;
            director.Evaluate();
            var result = new List<Vector3>();
            foreach (var line in File.ReadAllLines(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FINISH_FIXTURES"), "finish.txt")))
            {
                var words = line.Trim().Split(' ');
                if (words.Length != 2 || !words[0].StartsWith("finish-cpu-rockets.")) continue;
                var id = new NativeSignal(words[1]).Id;
                if (effect.InspectCpuParticleCount(id, out var count) != NativeResult.Ok) continue;
                for (var index = 0u; index < count; ++index)
                    if (effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok)
                        result.Add(new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ));
            }
            return result.ToArray();
        }

        static void Build(double from, double to, double all)
        {
            LiberaClipTestClip.Clear();
            asset = Package(rockets);
            var owner = new GameObject("Clip effect");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            var timeline = ScriptableObject.CreateInstance<TimelineAsset>();
            timeline.durationMode = TimelineAsset.DurationMode.FixedLength;
            timeline.fixedDuration = all;
            var track = timeline.CreateTrack<LiberaFxEffectTrack>(null, "Effect");
            var placed = track.CreateClip<LiberaClipTestClip>();
            placed.start = from;
            placed.duration = to - from;
            clip = (LiberaClipTestClip)placed.asset;
            director = new GameObject("Clip director").AddComponent<PlayableDirector>();
            director.playOnAwake = false;
            director.playableAsset = timeline;
            director.SetGenericBinding(track, effect);
        }

        static LiberaFxEffectAsset Package(byte[] bytes)
        {
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.SetPackageBytes(bytes);
            return package;
        }

        static void Clear()
        {
            if (director) UnityEngine.Object.DestroyImmediate(director.gameObject);
            if (effect) UnityEngine.Object.DestroyImmediate(effect.gameObject);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void End(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
#endif
