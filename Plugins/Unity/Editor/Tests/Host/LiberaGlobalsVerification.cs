using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Linq;
using System.Reflection;
using System.Threading;
using UnityEditor;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #290 (docs/design/game-api.md §9.2): LiberaFxGlobals, the globals of a running game. The same table as Unreal's
    /// Libera.Runtime.Globals and Godot's globals_smoke. GlobalSignals.lfxp and its list (Tests/GlobalGameIoTests.cs,
    /// WriteEngineFixture) are beside the file that LIBERAFX_UNITY_GAME_API_FIXTURE names.
    /// Run LiberaFx.Unity.Editor.LiberaGlobalsVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGlobalsVerification
    {
        const string Key = "LiberaGlobalsVerification.Active";
        static readonly LiberaFxGlobalId Wind = Id(0x11), PlaceId = Id(0x12), Tint = Id(0x13), Frame = Id(0x14), Level = Id(0x15), On = Id(0x16), Turn = Id(0x17),
            Lightning = Id(0x21), Hit = Id(0x22), Boom = Id(0x31), Tick = Id(0x32), Done = Id(0x33);
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly List<(LiberaFxGlobalId Id, Action<LiberaFxGameIoEvent> Handler)> bound = new List<(LiberaFxGlobalId, Action<LiberaFxGameIoEvent>)>();
        static readonly List<string> warnings = new List<string>();
        static byte[] package, without, trulyRandomSystem;
        static string list;
        static IEnumerator<object> script;
        static int lastFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "globals-verification.txt");

        static LiberaGlobalsVerification() => EditorApplication.playModeStateChanged += Changed;

        static LiberaFxGlobalId Id(int first) => new LiberaFxGlobalId(first.ToString("x2") + "b2c3d4-e5f6-4789-8abc-def012345678");

        // The first of two games: with a project.lfxsettings in Resources, whose globals a script uses before the first scene loads (#647).
        const string EarlyKey = "LiberaGlobalsVerification.Early", EarlyFolder = "Assets/LiberaGlobalsEarly";
        static NativeResult early = NativeResult.NotReady;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterAssembliesLoaded)]
        static void Early()
        {
            if (SessionState.GetBool(EarlyKey, false)) early = LiberaFxGlobals.SetProperty(Level, 2f);
        }

        static void EarlyGame()
        {
            Require(Resources.Load<LiberaFxGlobalsList>("project"), "The list in Resources.");
            Require(early == NativeResult.Ok, "A call before the first scene knows the list in Resources: " + early);
            Require(LiberaFxGlobals.TryGetProperty(Level, out float level) && level == 2, "Its value holds: " + level);
            Require(LiberaFxGlobals.TryGetProperty(Wind, out double[] wind) && wind.Length == 3 && wind[1] == 2, "The others have the list's initial values.");
        }

        static string Fixtures()
        {
            var path = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_GAME_API_FIXTURE");
            Require(!string.IsNullOrEmpty(path) && File.Exists(path), "Set LIBERAFX_UNITY_GAME_API_FIXTURE.");
            return Path.GetDirectoryName(path);
        }

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            Directory.CreateDirectory(EarlyFolder + "/Resources");
            File.Copy(Path.Combine(Fixtures(), "GlobalSignals.lfxsettings"), EarlyFolder + "/Resources/project.lfxsettings", true);
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            SessionState.SetBool(EarlyKey, true);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () =>
            {
                if (LiberaFxGlobals.SetProperty(Level, 1f) == NativeResult.NotReady) EditorApplication.isPlaying = true;
                else End(new InvalidOperationException("The editor has no globals while no game runs."));
            };
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false)) return;
            var isEarly = SessionState.GetBool(EarlyKey, false);
            if (isEarly && state == PlayModeStateChange.EnteredEditMode)
            {
                SessionState.EraseBool(EarlyKey);
                AssetDatabase.DeleteAsset(EarlyFolder);
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
                return;
            }
            if (state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                if (isEarly)
                {
                    EarlyGame();
                    EditorApplication.isPlaying = false;
                    return;
                }
                var folder = Fixtures();
                package = File.ReadAllBytes(Path.Combine(folder, "GlobalSignals.lfxp"));
                without = File.ReadAllBytes(Path.Combine(folder, "SignalBindings.lfxp"));
                trulyRandomSystem = File.ReadAllBytes(Path.Combine(folder, "TrulyRandomSystem.lfxp"));
                list = File.ReadAllText(Path.Combine(folder, "GlobalSignals.lfxsettings"));
                Application.logMessageReceived += (text, _, type) => { if (type != LogType.Log) warnings.Add(text); };
                Time.captureFramerate = 60;
                script = Script();
                lastFrame = Time.frameCount;
                EditorApplication.update += Next;
            }
            catch (Exception error) { End(error); }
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
                File.WriteAllText(ResultPath, "PASS: Unity globals: one store of the game, its types, handlers, senders, scenes and threads\n");
                End(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; End(error); }
        }

        static IEnumerator<object> Script()
        {
            for (var frame = 0; frame < 2; ++frame) yield return null; // until frames have the length set above
            var first = OnlyWhenUsed();
            while (first.MoveNext()) yield return null;
            Require(Ok(LiberaFxGlobals.SetList(LiberaFxGlobalList.Convert(list))) &&
                LiberaFxGlobals.SetList(System.Text.Encoding.UTF8.GetBytes(list)) == NativeResult.InvalidArgument, "The list, and what is not one: a game reads no JSON.");
            foreach (var part in new[] { EveryType(), RotationAndLength(), Handlers(), SeveralEffects(), FramesWithoutEffects(), ResumeInDebugger(), StateSignals(), Scenes(), Threads(), Seeds() })
            {
                while (part.MoveNext()) yield return null;
                foreach (var (id, handler) in bound) LiberaFxGlobals.UnbindSignal(id, handler);
                bound.Clear();
                foreach (var effect in effects) if (effect) Object.DestroyImmediate(effect.gameObject);
                effects.Clear();
            }
            Require(warnings.Count(text => text.Contains("has another type")) == 1 && warnings.Count(text => text.Contains("no global Input Property")) == 1,
                "Each wrong id and type is said once: " + string.Join(" | ", warnings));
        }

        static IEnumerator<object> OnlyWhenUsed()
        {
            var other = Place(without);
            yield return null;
            Require(!LiberaFxGlobals.HasStore, "A game without globals has no store.");
            Object.DestroyImmediate(other.gameObject);
            var effect = Place(package);
            Require(LiberaFxGlobals.HasStore, "The first effect with a global makes it.");
            Object.DestroyImmediate(effect.gameObject);
            effects.Clear();
        }

        static IEnumerator<object> EveryType()
        {
            var color = new Color(0.25f, 0.5f, 0.75f, 1);
            var place = new Vector3(1, 2, 3);
            var frame = Matrix4x4.TRS(new Vector3(4, 5, 6), Quaternion.Euler(0, 90, 0), new Vector3(1, 2, 3));
            Require(LiberaFxGlobals.TryGetProperty(Level, out float level) && level == 0.5f, "The list's initial value, without an effect: " + level);
            Require(Ok(LiberaFxGlobals.SetProperty(Level, 2.5f)) && Ok(LiberaFxGlobals.SetProperty(On, true)) && Ok(LiberaFxGlobals.SetProperty(Tint, color)) &&
                Ok(LiberaFxGlobals.SetProperty(PlaceId, place)) && Ok(LiberaFxGlobals.SetProperty(Frame, frame)) &&
                Ok(LiberaFxGlobals.SetProperty(Wind, new double[] { 4, 5, 6 })), "Set each type before the effect starts.");
            Require(LiberaFxGlobals.SetProperty(Wind, 1f) == NativeResult.InvalidValueType, "Another type.");
            for (var again = 0; again < 2; ++again)
                Require(LiberaFxGlobals.SetProperty(Id(0x77), 1f) == NativeResult.NodeNotFound, "An id that the project does not have.");
            var heard = 0;
            LiberaFxEffect effect = null;
            Bind(Boom, item =>
            {
                ++heard;
                Require(item.Name == "Boom" && item.GlobalId == Boom && item.Effect == effect && item.Values[0] == 7, "The event: " + item.Name + ", " + item.GlobalId);
                Require(Number(item, "LevelNow") == 2.5f && item.TryGetProperty("OnNow", out bool on) && on, "Its Float and Bool.");
                Require(item.TryGetProperty("TintNow", out Color tint) && tint == color, "Its Color: " + tint);
                Require(item.TryGetProperty("PlaceNow", out Vector3 at) && Vector3.Distance(at, place) < 1e-4f, "Its place: " + at);
                Require(item.TryGetProperty("FrameNow", out Matrix4x4 matrix) && Near(matrix, frame), "Its Matrix: " + matrix);
                Require(item.TryGetProperty("WindNow", out double[] wind) && wind.SequenceEqual(new double[] { 4, 5, 6 }), "Its numbers.");
                Require(!item.TryGetProperty("Nope", out double[] _), "No such Output Property.");
            });
            effect = Place(package);
            yield return null;
            Require(Ok(LiberaFxGlobals.SendSignal(Hit, 7f)) && heard == 0, "No handler inside the game's call.");
            yield return null;
            Require(heard == 1, "One Boom: " + heard);
            NoErrors();
            Require(LiberaFxGlobals.TryGetProperty(Tint, out Color readColor) && readColor == color && LiberaFxGlobals.TryGetProperty(PlaceId, out Vector3 readPlace) &&
                Vector3.Distance(readPlace, place) < 1e-4f && LiberaFxGlobals.TryGetProperty(Frame, out Matrix4x4 readFrame) && Near(readFrame, frame) &&
                LiberaFxGlobals.TryGetProperty(On, out bool readOn) && readOn && LiberaFxGlobals.TryGetProperty(Wind, out double[] readWind) &&
                readWind.SequenceEqual(new double[] { 4, 5, 6 }), "Read them back.");
            foreach (var id in new[] { Level, On, Tint, PlaceId, Frame, Wind }) Require(Ok(LiberaFxGlobals.ClearProperty(id)), "Clear " + id);
            Require(LiberaFxGlobals.TryGetProperty(Level, out level) && level == 0.5f, "The initial value again: " + level);
        }

        // #375: a rotation and a length, set, read back and read from an event; a Signal with a length.
        static IEnumerator<object> RotationAndLength()
        {
            var turn = Quaternion.Euler(20, 35, 15);
            Require(Ok(LiberaFxGlobals.SetPropertySpatial(Turn, SpatialValueKind.Rotation, new double[] { turn.x, turn.y, turn.z, turn.w })) &&
                Ok(LiberaFxGlobals.SetPropertySpatial(Level, SpatialValueKind.Length, new[] { 2.5 })), "Set a rotation and a length.");
            var heard = 0;
            LiberaFxEffect effect = null;
            bool Same(double[] inside) => Ok(effect.ConvertEffectToWorld(SpatialValueKind.Rotation, inside, out var world)) && world.Length == 4 &&
                Mathf.Abs(Quaternion.Dot(new Quaternion((float)world[0], (float)world[1], (float)world[2], (float)world[3]), turn)) > 0.99999f;
            Bind(Boom, item =>
            {
                ++heard;
                Require(item.Values[0] == 7 && Number(item, "LevelNow") == 2.5f, "Lengths in the event: " + item.Values[0] + ", " + Number(item, "LevelNow"));
                Require(item.TryGetProperty("TurnNow", out double[] inside) && Same(inside), "The rotation in the event.");
            });
            effect = Place(package);
            yield return null;
            Require(Ok(LiberaFxGlobals.SendSignalSpatial(Hit, SpatialValueKind.Length, new double[] { 7 })), "Send a length.");
            yield return null;
            Require(heard == 1, "One Boom: " + heard);
            NoErrors();
            Require(LiberaFxGlobals.TryGetProperty(Turn, out double[] read) && Same(read) && LiberaFxGlobals.TryGetProperty(Level, out float level) && level == 2.5f, "Read them back.");
            Require(Ok(LiberaFxGlobals.ClearProperty(Turn)) && Ok(LiberaFxGlobals.ClearProperty(Level)), "Clear them.");
        }

        static IEnumerator<object> Handlers()
        {
            var ages = new List<float>();
            void Age(LiberaFxGameIoEvent item) => ages.Add(Number(item, "Age"));
            Require(LiberaFxGlobals.BindSignal(Id(0x78), Age) == NativeResult.NodeNotFound && LiberaFxGlobals.BindSignal(Tick, null) == NativeResult.InvalidArgument,
                "A wrong id, and no handler.");
            Bind(Tick, Age);
            Bind(Tick, Age);
            var effect = Place(package);
            yield return null;
            Require(ages.Count == 2 && Math.Abs(ages[0] - 1 / 120f) < 1e-5 && Math.Abs(ages[1] - 2 / 120f) < 1e-5,
                "Two steps in one frame, each with its own value: " + string.Join(", ", ages));

            var order = "";
            LiberaFxGameIoEvent kept = null;
            void First(LiberaFxGameIoEvent _) => order += "a";
            void Last(LiberaFxGameIoEvent _) => order += "c";
            void Second(LiberaFxGameIoEvent item)
            {
                order += "b";
                kept = item;
                LiberaFxGlobals.UnbindSignal(Boom, First);
                Bind(Boom, Last);
                if (item.Effect) item.Effect.Stop();
                Require(Number(item, "LevelNow") == 0.5f, "Readable after Stop in the handler.");
            }
            void Any(LiberaFxGameIoEvent item) { if (item.GlobalId == Boom) order += "."; }
            LiberaFxGlobals.SignalReceived += Any;
            Bind(Boom, First);
            Bind(Boom, Second);
            LiberaFxGlobals.SendSignal(Hit, 1f);
            yield return null;
            NoErrors();
            Require(order == "ab.", "In the order of binding, then SignalReceived: " + order);
            Require(!kept.TryGetProperty("LevelNow", out float _), "Nothing after the handler.");
            order = "";
            Require(Ok(effect.Restart()), "Restart: " + effect.LastError);
            LiberaFxGlobals.SendSignal(Hit, 1f);
            yield return null;
            LiberaFxGlobals.SignalReceived -= Any;
            Require(order == "bc.", "Bindings stay over a Restart, and change from the next event: " + order);
            Require(Ok(LiberaFxGlobals.UnbindSignal(Boom, Last)) && LiberaFxGlobals.UnbindSignal(Boom, Last) == NativeResult.NodeNotFound, "Unbind.");
        }

        static IEnumerator<object> SeveralEffects()
        {
            var senders = new List<LiberaFxEffect>();
            int struck = 0, own = 0;
            Bind(Boom, item => senders.Add(item.Effect));
            LiberaFxEffect one = Place(package), two = Place(package);
            foreach (var effect in new[] { one, two })
                effect.BindSignal("Struck", item => { ++struck; if (item.Effect == effect && !item.GlobalId.IsValid) ++own; });
            yield return null;
            LiberaFxGlobals.SendSignal(Hit, 1f);
            LiberaFxGlobals.SendSignal(Lightning);
            yield return null;
            Require(senders.Count == 2 && senders.Contains(one) && senders.Contains(two), "Both hear it once, and each is the sender of its answer: " + senders.Count);
            Require(struck == 2 && own == 2, "An effect's own event names its effect and no global: " + struck + ", " + own);

            var ends = new List<LiberaFxEffect>();
            int done = 0, withEffect = 0;
            Bind(Done, item => { ++done; if (item.Effect) ++withEffect; });
            // Whichever comes first ends the other.
            Bind(Boom, item =>
            {
                if (ends.Count != 0) return;
                ends.Add(item.Effect == one ? two : one);
                Object.DestroyImmediate(ends[0].gameObject);
            });
            senders.Clear();
            LiberaFxGlobals.SendSignal(Hit, 2f);
            yield return null;
            NoErrors();
            Require(senders.Count == 1 && senders[0], "The Signal of an effect that a handler destroyed is not heard: " + senders.Count);
            done = withEffect = 0;
            Require(Ok(senders[0].Finish()), "Finish.");
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(done == 1 && withEffect == 1, "What the end of an effect sends: " + done + ", " + withEffect);
        }

        // What the game sends while no effect plays is not kept for one that starts later.
        static IEnumerator<object> FramesWithoutEffects()
        {
            var booms = new List<double>();
            Bind(Boom, item => booms.Add(item.Values[0]));
            LiberaFxGlobals.SetProperty(Level, 9f);
            LiberaFxGlobals.SendSignal(Hit, 1f);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            var effect = Place(package);
            LiberaFxGlobals.SendSignal(Hit, 2f);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(booms.SequenceEqual(new[] { 2d }), "Only what was sent since it plays: " + string.Join(", ", booms));
            Require(effect.TryGetProperty("LevelNow", out float level) && level == 9, "But the value that holds: " + level);
            // Nor for a paused one.
            effect.Pause();
            LiberaFxGlobals.SendSignal(Hit, 3f);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            effect.Resume();
            LiberaFxGlobals.SendSignal(Hit, 4f);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(booms.SequenceEqual(new[] { 2d, 4d }), "What was sent in a pause is not heard after it: " + string.Join(", ", booms));
            LiberaFxGlobals.ClearProperty(Level);
        }

        // As Unreal's Libera.Runtime.Debugger.Resume: the debugger's worker has the host while a frame stands in it. A resume in that time
        // must not touch it, and what the game sent in the pause still passes by unheard.
        static IEnumerator<object> ResumeInDebugger()
        {
            var booms = new List<double>();
            Bind(Boom, item => booms.Add(item.Values[0]));
            var effect = Place(package);
            yield return null;
            var invitation = Guid.NewGuid().ToString("N");
            using (var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(20)))
            using (var pipe = new NamedPipeServerStream("LiberaFx.ExecutionDebug." + invitation, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous))
            {
                var hash = 14695981039346656037UL;
                foreach (var each in package) hash = unchecked((hash ^ each) * 1099511628211UL);
                byte[] Tell(byte operation) => LiberaFxPackageDebuggerVerification.Exchange(pipe, hash, operation, deadline.Token);
                Require(Ok(effect.GetDebuggerGeneration(out var generation)), "The debugger's generation.");
                var connect = pipe.WaitForConnectionAsync(deadline.Token);
                Require(Ok(effect.AttachExecutionDebugger(generation, null, 0, invitation)), "Attach.");
                connect.GetAwaiter().GetResult();
                Require(Tell(1)[5] == 0, "The attached effect.");
                LiberaFxGlobals.SendSignal(Hit, 1f);
                for (var frame = 0; frame < 200 && booms.Count == 0; ++frame) { Thread.Sleep(2); yield return null; }
                Require(booms.SequenceEqual(new[] { 1d }), "With the debugger it hears the game: " + string.Join(", ", booms));

                Require(Tell(4)[5] == 0, "Arm Pause.");
                for (var frame = 0; frame < 200 && Tell(0)[4] != 2; ++frame) { Thread.Sleep(2); yield return null; }
                Require(Tell(0)[4] == 2, "The frame stands in the debugger.");
                effect.Pause();
                LiberaFxGlobals.SendSignal(Hit, 2f);
                Require(Ok(effect.Resume()) && Tell(0)[4] == 2, "Resume while the worker has the effect.");
                Require(Tell(6)[5] == 0, "Go on.");
                for (var frame = 0; frame < 30; ++frame) { Thread.Sleep(2); yield return null; }
                Require(booms.SequenceEqual(new[] { 1d }), "What was sent in the pause is not heard after it: " + string.Join(", ", booms));
                LiberaFxGlobals.SendSignal(Hit, 3f);
                for (var frame = 0; frame < 200 && booms.Count == 1; ++frame) { Thread.Sleep(2); yield return null; }
                Require(booms.SequenceEqual(new[] { 1d, 3d }), "What is sent after it is: " + string.Join(", ", booms));
                Require(Ok(effect.DetachExecutionDebugger()), "Detach.");
            }
        }

        static IEnumerator<object> Scenes()
        {
            var booms = new List<float>();
            Bind(Boom, item => booms.Add(Number(item, "LevelNow")));
            LiberaFxGlobals.SetProperty(Level, 9f);
            Place(package);
            yield return null;
            var old = SceneManager.GetActiveScene();
            SceneManager.SetActiveScene(SceneManager.CreateScene("Globals"));
            var gone = SceneManager.UnloadSceneAsync(old);
            while (!gone.isDone) yield return null;
            Place(package);
            yield return null;
            LiberaFxGlobals.SendSignal(Hit, 1f);
            yield return null;
            Require(booms.SequenceEqual(new[] { 9f }), "Values and bindings stay over a scene change: " + string.Join(", ", booms));
            LiberaFxGlobals.ClearProperty(Level);
        }

        static IEnumerator<object> Threads()
        {
            const int Count = 200;
            int booms = 0, failed = 0;
            Bind(Boom, _ => ++booms);
            Place(package);
            var thread = new Thread(() =>
            {
                for (var index = 0; index < Count; ++index)
                    if (!Ok(LiberaFxGlobals.SetProperty(Level, index)) || !Ok(LiberaFxGlobals.SendSignal(Hit, (float)index))) ++failed;
            });
            thread.Start();
            while (thread.IsAlive) yield return null;
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(failed == 0 && booms == Count && LiberaFxGlobals.TryGetProperty(Level, out float level) && level == Count - 1,
                "Calls from another thread while effects advance: " + booms + " heard, " + failed + " failed");
            LiberaFxGlobals.ClearProperty(Level);
        }

        static void Bind(LiberaFxGlobalId id, Action<LiberaFxGameIoEvent> handler)
        {
            Require(Ok(LiberaFxGlobals.BindSignal(id, handler)), "Bind " + id);
            bound.Add((id, handler));
        }

        // #416 (docs/design/game-seed.md §4): who takes a seed of the game, and which. The numbers are the same in every engine.
        static IEnumerator<object> Seeds()
        {
            byte[] WithFlags(byte low, byte high)
            {
                var bytes = (byte[])without.Clone();
                bytes[21] |= low;
                bytes[22] |= high; // the header flags that say where the seed comes from (LbSpawnablePackage.h)
                return bytes;
            }
            var asks = WithFlags(0x80, 2);
            var trulyRandom = WithFlags(0, 1);
            Require(Place(asks).InstanceSeed == 0x916461b9, "A game that sets no seed starts from a fixed one: " + LiberaFxRandom.State);
            LiberaFxRandom.SetGameSeed(5);
            var fire = Place(asks);
            Require(fire.InstanceSeed == 0xe6b4526e, "The first: " + fire.InstanceSeed);
            Require(Place(without).InstanceSeed == 0, "Use Seed takes none.");
            Require(Place(trulyRandom).InstanceSeed != Place(trulyRandom).InstanceSeed, "Truly Random takes none.");
            Require(Ok(fire.Play()) && fire.InstanceSeed == 0xe6b4526e, "One that plays already keeps its seed.");
            var placed = Place(asks);
            Require(placed.InstanceSeed == 0xb8b7745a, "The second: " + placed.InstanceSeed);
            placed.Seed = 77;
            Require(placed.OverrideSeed && Ok(placed.Restart()) && placed.InstanceSeed == 77, "Override Seed: " + placed.InstanceSeed);
            placed.ClearSeed();
            Require(Ok(placed.Restart()) && placed.InstanceSeed == 0xa7c8ec6f, "It took none, and without it the next one: " + placed.InstanceSeed);
            var state = LiberaFxRandom.State;
            Require(state.Equals(new LiberaFxRandomState { gameSeed = 5, counter = 3 }), "The state: " + state);
            state.counter = 1;
            LiberaFxRandom.State = state;
            Require(Place(asks).InstanceSeed == 0xb8b7745a, "Go on from a state.");
            LiberaFxRandom.RepeatEverything = true;
            LiberaFxRandom.SetGameSeed(5);
            Require(Place(trulyRandom).InstanceSeed == 0x1912aa83 && Place(asks).InstanceSeed == 0xe6b4526e, "Truly Random repeats and still takes none.");
            // An effect with a seed of its own and a particle system set to Truly Random: one number for the play, none with a typed seed.
            LiberaFxRandom.SetGameSeed(5);
            var once = new LiberaFxRandomState { gameSeed = 5, repeatedCounter = 1 };
            var mixed = Place(trulyRandomSystem);
            Require(mixed.InstanceSeed == 0 && LiberaFxRandom.State.Equals(once), "A truly random system: " + mixed.InstanceSeed + ", " + LiberaFxRandom.State);
            mixed.Seed = 77;
            Require(Ok(mixed.Restart()) && mixed.InstanceSeed == 77 && LiberaFxRandom.State.Equals(once), "Override Seed stands in for it: " + LiberaFxRandom.State);
            LiberaFxRandom.RepeatEverything = false;
            // An effect with a seed of its own in which a Random node is Shared: one number for the play, none with a typed seed.
            LiberaFxRandom.SetGameSeed(5);
            var part = Place(WithFlags(0, 2));
            Require(part.InstanceSeed == 0 && LiberaFxRandom.State.counter == 1, "A shared part takes one: " + part.InstanceSeed + ", " + LiberaFxRandom.State);
            part.Seed = 77;
            Require(Ok(part.Restart()) && LiberaFxRandom.State.counter == 1, "and none with a typed seed: " + LiberaFxRandom.State);
            // A generator of the game stands in for the shared source, which goes on where it was.
            LiberaFxRandom.SetGameSeed(5);
            var asked = 0;
            var inner = NativeResult.Ok;
            LiberaFxRandom.Source = () =>
            {
                if (++asked == 2) inner = fire.Restart();
                return asked < 3 ? 1234u : throw new InvalidOperationException("no seed");
            };
            Require(Place(asks).InstanceSeed == 1234 && Place(without).InstanceSeed == 0 && asked == 1 && LiberaFxRandom.State.counter == 0, "The generator of the game: " + asked);
            Require(Place(asks).InstanceSeed == 1234 && inner == NativeResult.Busy && asked == 2, "A play inside it is refused: " + inner + ", " + asked);
            NoErrors();
            Require(Place(asks).InstanceSeed == 0xe6b4526e && Place(asks).InstanceSeed == 0xb8b7745a, "No seed: the shared source gives it.");
            Require(warnings.RemoveAll(text => text.Contains("gave no seed")) == 1, "It is told once: " + string.Join(" | ", warnings));
            LiberaFxRandom.Source = null;
            Require(Place(asks).InstanceSeed == 0xa7c8ec6f && asked == 4, "Back to the shared source.");
            yield return null;
            NoErrors();
        }

        // #352 (docs/design/sound.md §2): the State Signal. The rules are Core's (StateSignalTests.cpp); here: what Unity adds.
        static IEnumerator<object> StateSignals()
        {
            var effect = Place(package);
            var play = effect.EffectId;
            Require(play != 0 && LiberaFxGlobals.FindEffect(play) == effect, "It has an ID before somebody listens.");
            var heard = "";
            Action<ulong, ulong, LiberaFxStateSignalType, LiberaFxGoneReason> hear = (id, instance, type, reason) =>
            {
                if (id != play) return;
                Require(instance == 0, "Of the effect.");
                heard += type + (reason == LiberaFxGoneReason.None ? "; " : " " + reason + "; ");
            };
            LiberaFxGlobals.StateSignal += hear;
            Bind(Boom, item => { if (item.EffectId == play) heard += "Boom; "; });
            effect.BindSignal("Struck", item => { Require(item.EffectId == play && item.InstanceNumber == 0, "An own Signal has the ID."); heard += "Struck; "; });
            void Heard(string what, string text)
            {
                Require(heard == text, what + ": " + heard);
                heard = "";
            }
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("Nothing happened", "");
            effect.Pause();
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("Paused", "Paused; ");
            effect.Resume();
            LiberaFxGlobals.SendSignal(Hit, 1f);
            LiberaFxGlobals.SendSignal(Lightning);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Heard("Resumed, before its Signals", "Resumed; Struck; Boom; ");
            effect.Pause();
            effect.Resume();
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("There and back in one frame", "");
            effect.Stop();
            Require(effect.EffectId == 0 && LiberaFxGlobals.FindEffect(play) == null, "No ID and no effect after Stop.");
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("Stopped", "Gone Stopped; ");
            Require(Ok(effect.Play()) && effect.EffectId > play, "A new ID.");
            play = effect.EffectId;
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("A new play says nothing", "");
            effect.gameObject.SetActive(false);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Heard("Its object is switched off", "Gone OwnerGone; ");
            effect.gameObject.SetActive(true);
            Require(Ok(effect.Play()), "Again.");
            play = effect.EffectId;
            yield return null;
            Object.Destroy(effect.gameObject);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Heard("Its object is destroyed", "Gone OwnerGone; ");
            LiberaFxGlobals.StateSignal -= hear;
            NoErrors();
        }

        static LiberaFxEffect Place(byte[] bytes)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject("Globals effect");
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Set(effect, "playOnEnable", false);
            effect.Package = asset;
            owner.SetActive(true);
            effects.Add(effect);
            Require(Ok(effect.Play()), "Play: " + effect.LastError);
            return effect;
        }

        static float Number(LiberaFxGameIoEvent item, string name) => item.TryGetProperty(name, out float value) ? value : -1;

        static bool Near(Matrix4x4 left, Matrix4x4 right) => Enumerable.Range(0, 16).All(index => Math.Abs(left[index] - right[index]) < 1e-4f);

        // A handler's exception goes to the log, and the others are still called.
        static void NoErrors() => Require(!warnings.Any(text => text.Contains(nameof(InvalidOperationException))), string.Join(" | ", warnings));

        static bool Ok(NativeResult result) => result == NativeResult.Ok;

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void End(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            SessionState.EraseBool(EarlyKey);
            AssetDatabase.DeleteAsset(EarlyFolder);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
