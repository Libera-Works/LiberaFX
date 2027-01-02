using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #290 (docs/design/game-api.md §3 and the scenario of §4, the rows of stage A2): the LiberaFxEffect component's states,
    /// play / play again / pause / resume / restart / finish / stop, Signals and properties by name, calls from another
    /// thread, a package that cannot play and one that waits for a library. The same table as Unreal's Libera.Runtime.GameApi
    /// and Godot's game_api_smoke. Fixtures: RootGameIo.lfxp (Input Property "position", Input Signal "trigger" -> Output
    /// Signal "finished", Output Property "tint"), NestedReports.lfxp and .container beside it,
    /// finish-cpu-rockets.lfxp and finish-launch.lfxp (Tests/FinishFixtures.cs), and gpu-point-set-library-soft.lfxp (one soft library slot, GPU particles). Set LIBERAFX_UNITY_GAME_API_FIXTURE (the
    /// file), LIBERAFX_UNITY_FINISH_FIXTURES and
    /// LIBERAFX_UNITY_POINT_SET_FIXTURES (directories). InstanceLimit.lfxp is read beside the first.
    /// Run LiberaFx.Unity.Editor.LiberaGameApiVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static partial class LiberaGameApiVerification
    {
        const string Key = "LiberaGameApiVerification.Active";
        const string LibraryFolder = "Assets/LiberaGameApiLibraries";
        const double Step = 1d / 60;
        static string finishFixtures, pointSetFixtures;
        static byte[] gameIo;
        static LiberaFxEffect effect;
        static readonly List<LiberaFxGameIoEvent> signals = new List<LiberaFxGameIoEvent>();
        static readonly List<string> errors = new List<string>();
        static IEnumerator<object> script;
        static int lastFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "game-api-verification.txt");

        static LiberaGameApiVerification() => EditorApplication.playModeStateChanged += Changed;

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
                gameIo = File.ReadAllBytes(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE"));
                finishFixtures = Fixture("LIBERAFX_UNITY_FINISH_FIXTURES");
                pointSetFixtures = Fixture("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Time.captureFramerate = 60; // every frame advances the effect by exactly 1/60 s
                script = Script();
                lastFrame = Time.frameCount;
                EditorApplication.update += Next;
            }
            catch (Exception error) { End(error); }
        }

        static string Fixture(string variable)
        {
            var path = Environment.GetEnvironmentVariable(variable);
            Require(!string.IsNullOrEmpty(path) && (File.Exists(path) || Directory.Exists(path)), "Set " + variable + ".");
            return path;
        }

        // One step of the script per frame; each yield lets one frame of 1/60 s pass.
        static void Next()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                if (script.MoveNext()) return;
                EditorApplication.update -= Next;
                File.WriteAllText(ResultPath, "PASS: Unity game API: states, play, pause, restart, finish, stop, names, threads and loading\n");
                End(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; End(error); }
        }

        static IEnumerator<object> Script()
        {
            for (var frame = 0; frame < 2; ++frame) yield return null; // until frames have the length set above
            foreach (var part in new[] { ReadsAtLoad(), PlayAndPause(), Names(), NamesByNumber(), InitialValues(), GameValues(), Places(), StartStep(), OverAtOnce(), PausesQueued(), ForcesAGroup(), BindsSignals(), Stops(), Threads(), Finishes(), Fails(), FailsWhilePlaying(), TellsItsEnd(), EndsInAHandler(), WhenFinished(), Spawns(), CountsLeftOut(), WaitsForLibrary() })
                while (part.MoveNext()) yield return null;
        }

        // #589: what a game does when Unity has loaded the asset. Before any play of it.
        static IEnumerator<object> ReadsAtLoad()
        {
            var readings = LiberaNative.libera_package_readings();
            var loaded = Asset(gameIo);
            loaded.ReadAtLoad();
            for (var wait = 0; wait < 5000 && LiberaNative.libera_package_readings() == readings; ++wait) System.Threading.Thread.Sleep(1);
            Require(LiberaNative.libera_package_readings() == readings + 1, "The package is read when its asset is loaded.");
            Place(gameIo); // of the same bytes
            Play();
            for (var frame = 0; frame < 3; ++frame) yield return null;
            UnityEngine.Object.DestroyImmediate(loaded);
            readings = LiberaNative.libera_package_readings() - readings;
            Require(readings == 1, "The first start reads nothing, not " + (readings - 1) + " times.");
        }

        static IEnumerator<object> PlayAndPause()
        {
            Place(gameIo);
            Is(LiberaFxEffectState.Idle, "Before Play");
            var readings = LiberaNative.libera_package_readings(); // #652
            Require(effect.GetGameIoPorts().Count != 0, "The Signals and properties are known before Play.");
            Require(!effect.IsPlaying && effect.EffectTime == 0, "Nothing plays before Play.");
            Require(Ok(effect.Stop()) && Ok(effect.Finish()), "Stop and Finish of an idle effect do nothing.");
            Is(LiberaFxEffectState.Idle, "After them");
            Require(Ok(effect.Pause()) && !effect.IsPaused, "An idle effect cannot be paused.");
            Require(effect.SendSignal("trigger") == NativeResult.NotReady, "An idle effect takes no Signal.");
            Require(!effect.TryGetProperty("position", out double[] _), "An idle effect has no values.");
            Play();
            for (var frame = 0; frame < 3; ++frame) yield return null;
            var time = effect.EffectTime;
            Require(Math.Abs(time - 3 * Step) < 1e-5, "The effect time in seconds: " + time);
            Require(Ok(effect.Play()) && effect.EffectTime == time, "Play on a playing effect does nothing.");
            Require(Ok(effect.Pause()) && Ok(effect.Pause()), "Pause, twice.");
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Is(LiberaFxEffectState.Playing, "Paused is not a state");
            Require(effect.IsPaused && effect.IsPlaying && effect.EffectTime == time, "The time stands still in a pause.");
            Require(Ok(effect.Play()) && !effect.IsPaused && effect.EffectTime == time, "Play goes on when paused.");
            yield return null;
            Require(Math.Abs(effect.EffectTime - time - Step) < 1e-5, "It goes on from there: " + effect.EffectTime);
            Require(Ok(effect.Pause()) && Ok(effect.Resume()) && !effect.IsPaused, "Resume ends the pause.");
            time = effect.EffectTime;
            effect.TimeScale = 2;
            yield return null;
            Require(Math.Abs(effect.EffectTime - time - 2 * Step) < 1e-5, "Twice as fast: " + (effect.EffectTime - time));
            Require(Ok(effect.Restart()) && effect.EffectTime == 0, "Restart plays from 0.");
            Is(LiberaFxEffectState.Playing, "Restart");
            readings = LiberaNative.libera_package_readings() - readings;
            Require(readings <= 1, "The ports, a start and a restart read the package once, not " + readings + " times.");
        }

        static IEnumerator<object> Names()
        {
            Place(gameIo);
            Play();
            yield return null;
            Require(effect.GetGameIoPorts().Select(port => port.Name).OrderBy(name => name, StringComparer.Ordinal)
                .SequenceEqual(new[] { "finished", "position", "tint", "trigger" }), "The Signals and properties of the package.");
            Require(effect.TryGetProperty("position", out double[] before) && before.Length == 3, "Read an Input Property.");
            Require(effect.TryGetProperty("tint", out Color _), "Read an Output Property.");
            Require(Ok(effect.SetProperty("position", new Vector3(1, 2, 3))), "Set a position: " + effect.LastError);
            yield return null;
            Require(effect.TryGetProperty("position", out Vector3 position) && Vector3.Distance(position, new Vector3(1, 2, 3)) < 1e-4f,
                "Read it back: " + position);
            Require(Ok(effect.ClearProperty("position")), "Clear it: " + effect.LastError);
            yield return null;
            Require(effect.TryGetProperty("position", out double[] cleared) && cleared.SequenceEqual(before), "Cleared: the package's value again.");
            Require(!effect.TryGetProperty("position", out float _) && !effect.TryGetProperty("no such", out double[] _),
                "A property has its width and its name.");
            Require(!Ok(effect.SetProperty("no such", 1f)) && !Ok(effect.SetProperty("position", 1f)) && !Ok(effect.ClearProperty("no such")) &&
                !Ok(effect.SendSignal("no such")) && effect.IsPlaying, "An unknown name or a wrong value is refused, and the effect goes on.");
            signals.Clear();
            Require(Ok(effect.SendSignal("trigger")) && signals.Count == 0, "The answer to a Signal does not come inside the call.");
            yield return null;
            Require(signals.Count == 1 && signals[0].Name == "finished" && signals[0].InstanceId == 0, "It comes with the next frame.");
        }

        // #593: a name that the game keeps with its number does what its text does.
        static IEnumerator<object> NamesByNumber()
        {
            var place = new LiberaFxName("position");
            var trigger = new LiberaFxName("trigger");
            var finished = new LiberaFxName("finished");
            var unknown = new LiberaFxName("no such");
            Require(place.Text == "position" && place.Id != 0 && place == new LiberaFxName("position") && place != trigger &&
                default(LiberaFxName) == new LiberaFxName("") && default(LiberaFxName).Text == "" && default(LiberaFxName).Id == 0, "A name and its number.");
            Place(gameIo);
            Require(Ok(effect.SetProperty(place, new Vector3(1, 2, 3))) && effect.SetProperty(unknown, 1f) == NativeResult.NodeNotFound &&
                effect.SetProperty(default(LiberaFxName), 1f) == effect.SetProperty("", 1f), "Before Play: " + effect.LastError);
            Play();
            yield return null;
            Require(effect.TryGetProperty("position", out Vector3 first) && Vector3.Distance(first, new Vector3(1, 2, 3)) < 1e-4f, "The value waited: " + first);
            Require(Ok(effect.SetProperty(place, new Vector3(4, 5, 6))) && effect.TryGetProperty(place, out Vector3 second) &&
                Vector3.Distance(second, new Vector3(4, 5, 6)) < 1e-4f, "Set and read by number.");
            Require(Ok(effect.ClearProperty(place)) && Ok(effect.SetProperty("position", new Vector3(7, 8, 9))) && Ok(effect.ClearProperty(place)) &&
                effect.TryGetProperty(place, out Vector3 cleared) && Vector3.Distance(cleared, new Vector3(7, 8, 9)) > 1, "The text and the number are one property.");
            foreach (var none in new[] { default, unknown })
                Require(effect.SetProperty(none, 1f) == NativeResult.NodeNotFound && effect.ClearProperty(none) == NativeResult.NodeNotFound &&
                    effect.SendSignal(none) == NativeResult.NodeNotFound && !effect.TryGetProperty(none, out double[] _), "No such name: '" + none + "'.");
            Require(effect.SetProperty("", 1f) == NativeResult.NodeNotFound && effect.SendSignal("") == NativeResult.NodeNotFound, "An empty text is the same.");
            var ok = true;
            Action calls = () =>
            {
                for (var index = 0; index < 20; ++index)
                    ok &= effect.SetProperty(place, new Vector3(index, 0, 0)) == NativeResult.Ok & effect.SetProperty("position", Vector3.one) == NativeResult.Ok;
            };
            calls();
            var allocations = LiberaManagedAllocations.Count(calls);
            Require(ok && allocations == 0, "40 properties set, by number and by text: " + allocations + " allocations.");
            signals.Clear();
            Require(Ok(effect.SendSignal(trigger)), "Send by number: " + effect.LastError);
            yield return null;
            Require(signals.Count == 1 && signals[0].NameId == finished && signals[0].Name == "finished", "The event has the name and its number.");
            Require(Ok(effect.Stop(trigger)) && effect.IsPlaying, "Stop with a Signal by number leaves the end to the effect.");
            Require(Ok(effect.Stop(default(LiberaFxName))) && !effect.IsPlaying, "No name stops at once.");
        }

        // A place comes back as it was set, whatever the effect's origin is: the owner's place, or that of SetEffectOrigin.
        // Places.lfxp: "where" (World Position), "point" (Vector3) and "frame" (Matrix), each given back as "...Out"; "relative"
        // (where) and "owner" (the Owner Matrix) are numbers relative to the origin, which ConvertEffectToWorld takes.
        static IEnumerator<object> Places()
        {
            var package = File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), "Places.lfxp"));
            var ownerPlace = new Vector3(5, 2, -3);
            var place = new Vector3(1.2f, -3.4f, 5.6f);
            var frame = Matrix4x4.TRS(new Vector3(-.7f, .8f, .9f), Quaternion.Euler(25, -40, 70), new Vector3(1, 2, 3));
            foreach (var chosen in new[] { false, true })
            {
                Place(package);
                effect.transform.SetPositionAndRotation(ownerPlace, Quaternion.Euler(10, 130, 20));
                var origin = chosen ? new Vector3(-10, 20, 4) : ownerPlace;
                if (chosen) effect.SetEffectOrigin(origin);
                Play();
                Require(Ok(effect.SetProperty("where", place)) && Ok(effect.SetProperty("point", place)) && Ok(effect.SetProperty("frame", frame)),
                    "Set the places: " + effect.LastError);
                for (var step = 0; step < 2; ++step) yield return null;
                var when = chosen ? ", origin chosen: " : ", origin at the owner: ";
                Require(Vector3.Distance(effect.EffectPositionToWorld(Vector3.zero), origin) < 1e-4f, "The effect's origin" + when + effect.EffectPositionToWorld(Vector3.zero));
                foreach (var name in new[] { "where", "whereOut", "point", "pointOut" })
                    Require(effect.TryGetProperty(name, out Vector3 read) && Vector3.Distance(read, place) < 1e-4f, name + when + read);
                foreach (var name in new[] { "frame", "frameOut" })
                {
                    Require(effect.TryGetProperty(name, out Matrix4x4 read), name + when + "not read");
                    for (var index = 0; index < 16; ++index) Require(Math.Abs(read[index] - frame[index]) < 1e-4f, name + when + read);
                }
                Require(effect.TryGetProperty("relative", out double[] relative) &&
                    Ok(effect.ConvertEffectToWorld(SpatialValueKind.Position, relative, out var there)) &&
                    Vector3.Distance(new Vector3((float)there[0], (float)there[1], (float)there[2]), place) < 1e-4f, "Numbers relative to the origin, converted" + when);
                Require(effect.TryGetProperty("owner", out double[] owner) &&
                    Ok(effect.ConvertEffectToWorld(SpatialValueKind.Transform, owner, out var own)) &&
                    Vector3.Distance(new Vector3((float)own[3], (float)own[7], (float)own[11]), ownerPlace) < 1e-4f, "The Owner Matrix, converted" + when);
            }
        }

        // The start step publishes the Output Property "tint": it comes with the first frame, never inside Play or Restart.
        static IEnumerator<object> StartStep()
        {
            Place(gameIo);
            int heard = 0, inside = 0;
            var restarted = NativeResult.NotReady;
            effect.PropertyChanged += _ =>
            {
                if (++heard != 1) return;
                restarted = effect.Restart();
                inside = heard - 1;
            };
            Play();
            Require(heard == 0, "The start step's events came inside Play.");
            yield return null;
            Require(heard == 1 && inside == 0 && Ok(restarted), "They come with the first frame, and a handler's Restart does not call it again: " + heard + ", " + inside + ", " + restarted);
            yield return null;
            Require(heard > 1 && effect.IsPlaying, "The new play tells its own start values, one frame later: " + heard);
        }

        // It sends a Signal at time 0 and has nothing else to do. An idle effect lasts one step (root-as-spawnable.md): Playing
        // until the next frame, which delivers the Signal and ends it. Ended by the game before that frame, it is Ending until then.
        static IEnumerator<object> OverAtOnce()
        {
            var package = File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), "StartSignalOver.lfxp"));
            foreach (var finish in new[] { false, true })
            {
                Place(package);
                var heard = 0;
                var inside = LiberaFxEffectState.Idle;
                effect.SignalReceived += _ => { ++heard; inside = effect.State; };
                Require(Ok(effect.Play()), "Play: " + effect.LastError);
                if (finish) Require(Ok(effect.Finish(0)), "Finish before the first frame: " + effect.LastError);
                var state = finish ? LiberaFxEffectState.Ending : LiberaFxEffectState.Playing;
                Is(state, "Before the first frame");
                Require(effect.IsPlaying && heard == 0, "No event inside the call: " + heard);
                Require(Ok(effect.Play()), "Play again.");
                Is(state, "It does nothing");
                yield return null;
                Require(heard == 1 && inside == LiberaFxEffectState.Ending, "The next frame delivers its Signal while it is Ending: " + heard + ", " + inside);
                Is(LiberaFxEffectState.Finished, "Then");
                for (var frame = 0; frame < 2; ++frame) yield return null;
                Require(heard == 1, "Once: " + heard);
                Require(Ok(effect.Finish(0)) && Ok(effect.Pause()), "Finish and Pause of a finished effect.");
                Is(LiberaFxEffectState.Finished, "They do nothing");
            }
        }

        // Another script pauses the effect after its LateUpdate has put it into the frame: that frame leaves it out.
        static IEnumerator<object> PausesQueued()
        {
            Place(gameIo);
            Play();
            for (var frame = 0; frame < 2; ++frame) yield return null;
            var time = effect.EffectTime;
            typeof(LiberaFxEffect).GetMethod("LateUpdate", BindingFlags.NonPublic | BindingFlags.Instance).Invoke(effect, null);
            Require(effect.EffectTime == time, "Nothing moves before the frame of all effects: " + effect.EffectTime);
            Require(Ok(effect.Pause()), "Pause meanwhile: " + effect.LastError);
            yield return null;
            Require(effect.IsPaused && effect.EffectTime == time, "The pause drops it: from " + time + " to " + effect.EffectTime);
            Require(Ok(effect.Resume()), "Resume: " + effect.LastError);
            yield return null;
            Require(Math.Abs(effect.EffectTime - time - Step) < 1e-5, "It goes on from there: " + (effect.EffectTime - time));
        }

        // Two outer instances, each with one inside it, report on Ping. The handler of the first report forces the other outer
        // instance: its report and that of the instance inside it are taken back, whatever their order.
        static IEnumerator<object> ForcesAGroup()
        {
            var directory = Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE"));
            var outer = File.ReadAllBytes(Path.Combine(directory, "NestedReports.container"));
            Place(File.ReadAllBytes(Path.Combine(directory, "NestedReports.lfxp")));
            effect.SignalReceived += item =>
            {
                if (signals.Count == 1)
                    Require(Ok(effect.ForceTerminateChild(outer, (ulong)(3 - item.Values[0]))), "A handler forces the other outer instance: " + effect.LastError);
            };
            Play();
            Require(Ok(effect.SetProperty("Life", 10f)), "How long the instances live: " + effect.LastError);
            yield return null;
            Require(Ok(effect.SendSignal("Go", 1f)) && Ok(effect.SendSignal("Go", 2f)), "Two outer instances: " + effect.LastError);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(signals.Count == 0 && Ok(effect.SendSignal("Ping")), "All four report: " + effect.LastError);
            for (var frame = 0; frame < 2; ++frame)
            {
                yield return null;
                // An exception of a handler is only logged, so the forced call is checked here too.
                Require(signals.Count == 2 && signals[0].Values[0] == signals[1].Values[0] && errors.Count == 0,
                    "Only the reports of the first outer instance and its inner one arrive: " +
                    string.Join(", ", signals.Select(item => item.Values[0])) + " " + string.Join(" ", errors));
            }
            Require(effect.IsPlaying, "The effect goes on.");

            // A handler forces instance 1 and restarts: the new play has an instance 1 of its own, whose reports arrive.
            Place(File.ReadAllBytes(Path.Combine(directory, "NestedReports.lfxp")));
            var restarted = NativeResult.NotReady;
            void ForceAndRestart(LiberaFxGameIoEvent item)
            {
                effect.SignalReceived -= ForceAndRestart;
                restarted = effect.ForceTerminateChild(outer, 1);
                if (Ok(restarted)) restarted = effect.Restart();
            }
            effect.SignalReceived += ForceAndRestart;
            for (var play = 0; play < 2; ++play)
            {
                if (play == 0) Play();
                Require(Ok(effect.SetProperty("Life", 10f)), "How long the instances live: " + effect.LastError);
                yield return null;
                Require(Ok(effect.SendSignal("Go", 1f)), "One outer instance: " + effect.LastError);
                for (var frame = 0; frame < 2; ++frame) yield return null;
                signals.Clear();
                Require(Ok(effect.SendSignal("Ping")), "Both report: " + effect.LastError);
                yield return null;
            }
            Require(Ok(restarted) && signals.Count == 2 && errors.Count == 0,
                "The new play's instance 1 and the one inside it report: " + restarted + ", " + signals.Count + " " + string.Join(" ", errors));
        }

        static IEnumerator<object> Stops()
        {
            Place(gameIo);
            Play();
            yield return null;
            Require(Ok(effect.Stop()) && !effect.IsPlaying && effect.EffectTime == 0, "Stop ends it in the call.");
            Is(LiberaFxEffectState.Idle, "Stop");
            Require(Ok(effect.Stop()), "Stop again.");
            Play();
            Require(Ok(effect.Stop("no such")), "Stop with a Signal that the effect does not have.");
            Is(LiberaFxEffectState.Idle, "It is a Stop");
            Play();
            signals.Clear();
            Require(Ok(effect.SendSignal("trigger")) && Ok(effect.Stop()), "Stop after a Signal.");
            yield return null;
            Require(signals.Count == 0, "Stop drops what the game has not got yet.");
            Play();
            Require(Ok(effect.Stop("trigger")) && effect.IsPlaying, "Stop with a Signal leaves the end to the effect.");
            yield return null;
            Require(signals.Count == 1, "The effect got it.");
        }

        static IEnumerator<object> Threads()
        {
            Place(gameIo);
            Play();
            yield return null;
            var results = new List<NativeResult>();
            var told = new List<string>();
            Application.LogCallback log = (message, _, type) => { if (type == LogType.Warning) lock (told) told.Add(message); };
            Application.logMessageReceivedThreaded += log;
            Exception failure = null;
            var time = effect.EffectTime;
            var called = effect;
            var thread = new Thread(() =>
            {
                try
                {
                    for (var repeat = 0; repeat < 2; ++repeat)
                        results.AddRange(new[] { called.Play(), called.Restart(), called.Pause(), called.Resume(), called.Finish(), called.Stop(),
                            called.SendSignal("trigger"), called.SetProperty("position", new double[] { 1, 2, 3 }) });
                }
                catch (Exception error) { failure = error; }
            });
            thread.Start();
            thread.Join();
            Application.logMessageReceivedThreaded -= log;
            Require(failure == null, "A call from another thread throws: " + failure);
            Require(results.Count == 16 && results.All(result => result == NativeResult.Busy), "Calls from another thread are Busy: " + string.Join(", ", results));
            foreach (var call in new[] { "Restart", "Pause", "Finish", "Stop", "SendSignal" })
                Require(told.Count(message => message.Contains(": " + call + " was called from another thread")) == 1, call + " says so once.");
            Require(effect.IsPlaying && !effect.IsPaused && effect.EffectTime == time, "They do nothing.");
        }

        static IEnumerator<object> Finishes()
        {
            Place(File.ReadAllBytes(Path.Combine(finishFixtures, "finish-cpu-rockets.lfxp")));
            effect.GameTags = new[] { "GameApi" };
            Play();
            Require(LiberaFxGameTags.Find(new[] { "GameApi" }).Contains(effect), "A playing effect is found by its tag.");
            for (var frame = 0; frame < 6; ++frame) yield return null;
            Require(Ok(effect.Finish()) && effect.IsPlaying, "Finish: " + effect.LastError);
            Is(LiberaFxEffectState.Ending, "Finish while particles live");
            var frames = 0;
            for (; effect.IsPlaying && frames < 600; ++frames) yield return null;
            Require(frames > 1, "It waits for them.");
            Is(LiberaFxEffectState.Finished, "Once they are gone");
            Require(effect.EffectTime > 6 * Step, "The last time can be read: " + effect.EffectTime);
            Require(Ok(effect.Finish()) && Ok(effect.Pause()) && !effect.IsPaused, "Finish and Pause of a finished effect do nothing.");
            Is(LiberaFxEffectState.Finished, "After them");
            var last = effect.EffectTime;
            Require(Ok(effect.Stop("no such")) && effect.EffectTime == last, "Stop with a Signal leaves a finished effect alone.");
            Is(LiberaFxEffectState.Finished, "After it");
            Require(!LiberaFxGameTags.Find(new[] { "GameApi" }).Contains(effect), "A finished effect is not found by its tag.");
            Play();
            Require(effect.EffectTime == 0, "A finished effect plays from 0.");
            for (var frame = 0; frame < 6; ++frame) yield return null;
            Require(Ok(effect.Finish(0)), "Finish now: " + effect.LastError);
            yield return null;
            Is(LiberaFxEffectState.Finished, "With the next frame");

            // A Signal of the game ends this one: the Output Signal of its end comes although nothing advances after it.
            Place(File.ReadAllBytes(Path.Combine(finishFixtures, "finish-launch.lfxp")));
            Play();
            for (var frame = 0; frame < 60; ++frame) yield return null;
            Require(Ok(effect.SendSignal("hit")) && effect.IsPlaying, "The effect takes the Signal: " + effect.LastError);
            for (frames = 0; effect.State != LiberaFxEffectState.Finished && frames < 120; ++frames) yield return null;
            Is(LiberaFxEffectState.Finished, "After the explosion");
            yield return null;
            Require(signals.Count == 1 && signals[0].Name == "finished", "Its last Output Signal arrives.");

            // The handler of a frame's Signal sends another one and ends the effect in the same frame.
            Place(gameIo);
            Play();
            yield return null;
            effect.SignalReceived += SendOnce;
            Require(Ok(effect.SendSignal("trigger")) && signals.Count == 0, "Ask for the first answer.");
            yield return null;
            yield return null;
            Is(LiberaFxEffectState.Finished, "Ended inside a handler");
            Require(signals.Count == 2, "What a handler caused in the last frame comes in the next one: " + signals.Count);
        }

        static void SendOnce(LiberaFxGameIoEvent item)
        {
            effect.SignalReceived -= SendOnce;
            Require(Ok(effect.SendSignal("trigger")) && Ok(effect.Finish(0)), "Calls from inside a handler: " + effect.LastError);
        }

        static IEnumerator<object> Fails()
        {
            Place(null);
            Require(effect.Play() == NativeResult.NotReady && !string.IsNullOrEmpty(effect.LastError) && errors.Count == 0, "Without a package Play says why, and no handler runs inside the call.");
            Is(LiberaFxEffectState.Failed, "Without a package");
            Require(effect.GetGameIoPorts().Count == 0, "It has no Signals and properties.");
            yield return null;
            Require(errors.Count == 1 && errors[0] == effect.LastError, "The Error event comes with the frame: " + string.Join(" | ", errors));
            effect.Package = Asset(gameIo.Take(gameIo.Length / 2).ToArray());
            Require(!Ok(effect.Play()), "A broken package.");
            yield return null;
            Require(errors.Count == 2 && errors[1] == effect.LastError, "A broken package: the Error event has the message.");
            Is(LiberaFxEffectState.Failed, "A broken package");
            Require(Ok(effect.Stop()), "Stop of a failed effect.");
            Is(LiberaFxEffectState.Idle, "After it");
            effect.Package = Asset(gameIo);
            Play();
            yield return null;
            Require(errors.Count == 2 && string.IsNullOrEmpty(effect.LastError), "Another package plays: " + effect.LastError);
        }

        // An error while it plays: Failed, and it can be played again, also from the Error handler.
        static IEnumerator<object> FailsWhilePlaying()
        {
            Place(gameIo);
            Play();
            yield return null;
            Set(effect, "timeScale", -1f); // the property refuses it; the next frame cannot go on
            yield return null;
            Is(LiberaFxEffectState.Failed, "An error in a frame");
            Require(errors.Count == 1 && effect.enabled, "One Error, and the component stays enabled: " + errors.Count);
            effect.TimeScale = 1;
            var replayed = NativeResult.NotReady;
            effect.Error += (_, __) => { effect.TimeScale = 1; replayed = effect.Play(); };
            Play();
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(effect.EffectTime > 0, "Its time moves again: " + effect.EffectTime);
            Set(effect, "timeScale", -1f);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(Ok(replayed) && errors.Count == 2 && effect.IsPlaying && effect.EffectTime > 0,
                "Played again by the Error handler: " + replayed + ", " + effect.State + ", " + effect.EffectTime);
        }

        // An effect warns about instances left out (#376).
        static IEnumerator<object> CountsLeftOut()
        {
            Place(File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), "InstanceLimit.lfxp")));
            Set(effect, "m_MaxActivePerTemplate", 2);
            var warnings = new List<string>();
            Application.LogCallback log = (message, _, type) => { if (type == LogType.Warning && message.Contains("'Shot'")) warnings.Add(message); };
            Application.logMessageReceived += log;
            Play();
            yield return null;
            for (var shot = 0; shot < 4; ++shot) Require(Ok(effect.SendSignal("fire")), "Fire: " + effect.LastError);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Application.logMessageReceived -= log;
            Require(warnings.Count == 1 && warnings[0].Contains("Max Active Per Template"), "One warning names the group and the setting: " + string.Join(" ", warnings));
        }

        static IEnumerator<object> WaitsForLibrary()
        {
            var bytes = File.ReadAllBytes(Path.Combine(pointSetFixtures, "gpu-point-set-library-soft.lfxp"));
            bytes[28] = 0; // root GPU particles need a manually ended root, as in LiberaPointSetGpuVerification
            Place(bytes);
            Require(Ok(effect.Play()) && !effect.IsPlaying && errors.Count == 0, "Play waits: " + effect.LastError);
            Is(LiberaFxEffectState.Loading, "While the library is not bound");
            Require(effect.LastError.Contains("'Shapes' ("), "LastError names the library: " + effect.LastError);
            Require(effect.SendSignal("any") == NativeResult.NotReady, "A Signal while loading is not kept.");
            Require(Ok(effect.Stop()), "Stop cancels the wait.");
            Is(LiberaFxEffectState.Idle, "After it");
            yield return null;
            Is(LiberaFxEffectState.Idle, "It stays stopped");
            Require(Ok(effect.Play()), "Wait again.");
            Require(Ok(effect.Pause()) && effect.IsPaused, "Pause while waiting.");
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Is(LiberaFxEffectState.Loading, "Still waiting");
            AssetDatabase.DeleteAsset(LibraryFolder);
            Directory.CreateDirectory(LibraryFolder);
            const string file = "gpu-point-set-library-small.lfxpts";
            File.Copy(Path.Combine(pointSetFixtures, file), LibraryFolder + "/" + file);
            AssetDatabase.ImportAsset(LibraryFolder + "/" + file, ImportAssetOptions.ForceSynchronousImport);
            var library = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(LibraryFolder + "/" + file);
            Require(library && library.IsRegistered, "The library asset registers its content.");
            effect.Package.SetSoftLibraries(new[] { new LazyLoadReference<LiberaFxLibraryAsset>(library) });
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(effect.IsPlaying && effect.IsPaused && effect.EffectTime == 0, "It starts once the library is bound, and stays paused: " +
                effect.State + " " + effect.EffectTime + " " + effect.LastError);
            Require(Ok(effect.Resume()), "Resume.");
            yield return null;
            Require(effect.EffectTime > 0, "It goes on: " + effect.EffectTime);
            Require(Ok(effect.Stop()), "Stop: " + effect.LastError);

            // #581: a reference to an asset that is gone can never load: the effect plays without its points, no wait.
            AssetDatabase.DeleteAsset(LibraryFolder);
            Require(Ok(effect.Play()) && errors.Count == 0, "A broken library reference: " + effect.LastError);
            Is(LiberaFxEffectState.Playing, "Without the library");
            yield return null;
            Is(LiberaFxEffectState.Playing, "It goes on without it");
            Require(Ok(effect.Stop()), "Stop without the library: " + effect.LastError);

            // Another effect, given while this one waits, plays with its own seed and not with the one that this one waited with.
            var shared = (byte[])bytes.Clone();
            shared[21] |= 0x80;
            shared[22] |= 2; // the seed comes from the game, as in LiberaGlobalsVerification
            effect.Package = Asset(shared);
            Require(Ok(effect.Play()), "Wait with a seed of the game: " + effect.LastError);
            Is(LiberaFxEffectState.Loading, "Its library is not bound");
            var waited = effect.InstanceSeed;
            Set(effect, "engineBindings", null);
            effect.Package = Asset(gameIo);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(effect.IsPlaying, "The other effect plays: " + effect.State + " " + effect.LastError);
            var played = effect.InstanceSeed;
            Require(Ok(effect.Restart()) && waited != 0 && played != waited && played == effect.InstanceSeed,
                $"Its own seed is {effect.InstanceSeed}; it played with {played}, and the one before waited with {waited}.");
        }

        static LiberaFxEffectAsset Asset(byte[] bytes)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            return asset;
        }

        static void Place(byte[] bytes)
        {
            if (effect) UnityEngine.Object.DestroyImmediate(effect.gameObject);
            signals.Clear();
            errors.Clear();
            var owner = new GameObject("Game API effect");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Set(effect, "playOnEnable", false);
            effect.Package = bytes == null ? null : Asset(bytes);
            effect.SignalReceived += signals.Add;
            effect.Error += (_, message) => errors.Add(message);
            owner.SetActive(true);
        }

        static void Play()
        {
            Require(Ok(effect.Play()), "Play: " + effect.LastError);
            Is(LiberaFxEffectState.Playing, "Play");
        }

        static bool Ok(NativeResult result) => result == NativeResult.Ok;

        static void Is(LiberaFxEffectState expected, string when) =>
            Require(effect.State == expected, when + ": the state is " + effect.State + ", not " + expected + ". " + effect.LastError);

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void End(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            AssetDatabase.DeleteAsset(LibraryFolder);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
