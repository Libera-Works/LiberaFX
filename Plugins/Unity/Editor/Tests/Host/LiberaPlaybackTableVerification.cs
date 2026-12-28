using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #574 (docs/design/shared-plugin-code.md §2.4): plays playback-table.txt, the table of calls and what an effect does then, which
    /// every engine plays (Unreal Libera.Runtime.PlaybackTable, Godot playback_table_smoke). The grammar stands at the top of the table.
    /// A line that this player does not know is an error with its number.
    /// Fixtures: LIBERAFX_UNITY_FIXED_STEP_FIXTURES (--fixed-step-fixtures). Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPlaybackTableVerification
    {
        const string Key = "LiberaPlaybackTableVerification.Active", Engine = "unity", Table = "playback-table.txt";
        static readonly string[] engines = { "core", "unreal", "unreal/shared", "unity", "godot" }, fields = { "state", "time", "cpu", "call", "events" };
        static readonly string[] packages = { "loop", "short", "brief", "pair", "none" };
        static readonly string[] states = { "idle", "loading", "playing", "ending", "finished", "failed", "deleted" };

        sealed class Step
        {
            public int line;
            public string call;
            public readonly Dictionary<string, string> expected = new Dictionary<string, string>();
        }

        sealed class Case
        {
            public string name, package, handlerEvent, handlerCall;
            public bool absent;
            public readonly List<Step> steps = new List<Step>();
        }

        static readonly LiberaFxEffect[] both = new LiberaFxEffect[2]; // the effect of the case and the one beside it
        static readonly Dictionary<ulong, (int index, int play)> ids = new Dictionary<ulong, (int index, int play)>();
        static readonly int[] plays = new int[2], closed = new int[2]; // closed: plays that have told their end
        static readonly List<string> heard = new List<string>();
        static readonly List<string> report = new List<string>();
        static string handlerEvent, handlerCall;
        static IEnumerator<object> script;
        static int lastFrame, now; // now: frames of the case
        static Action late; // what the game does in this frame after the effects and before the frame of the shared world

        static string Folder => Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXED_STEP_FIXTURES");
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "playback-table-verification.txt");

        static LiberaPlaybackTableVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureFramerate = 60; // every frame is 1/60 s
                script = Script(Read(File.ReadAllLines(Path.Combine(Folder, Table))));
                lastFrame = Time.frameCount;
                LiberaFxGlobals.StateSignal += HearState;
                AfterEveryLateUpdate(MakeLate);
                EditorApplication.update += Next;
            }
            catch (Exception error) { End(string.Join("\n", report.Append(error.ToString()))); }
        }

        static void Next()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                if (script.MoveNext()) return;
                End(report.Count == 0 ? null : string.Join("\n", report));
            }
            catch (Exception error) { End(string.Join("\n", report.Append(error.ToString()))); }
        }

        static void End(string wrong)
        {
            EditorApplication.update -= Next;
            PlayerLoop.SetPlayerLoop(PlayerLoop.GetDefaultPlayerLoop());
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            File.WriteAllText(ResultPath, wrong == null ? "PASS: playback table\n" : "FAIL: " + wrong + "\n");
            if (wrong != null) Debug.LogError("FAIL: playback table\n" + wrong);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(wrong == null ? 0 : 1);
        }

        static IEnumerator<object> Script(List<Case> cases)
        {
            for (var frame = 0; frame < 2; ++frame) yield return null; // until frames have the length set above
            foreach (var item in cases.Where(item => !item.absent))
            {
                heard.Clear();
                ids.Clear();
                now = plays[0] = plays[1] = closed[0] = closed[1] = 0;
                (handlerEvent, handlerCall) = (item.handlerEvent, item.handlerCall);
                for (var index = 0; index < 2; ++index) both[index] = Place(item.package, index);
                var lines = new List<string>();
                var wrong = false;
                foreach (var step in item.steps)
                {
                    var parts = step.call.Split(':');
                    var refused = false;
                    if (parts[0] == "frame")
                        for (var frame = int.Parse(parts[1]); frame > 0; --frame)
                        {
                            ++now;
                            yield return null;
                            Remember();
                        }
                    else if (parts[0] == "late")
                    {
                        ++now;
                        World().enabled = false; // MakeLate gives it its frame
                        late = () => refused = Make(step.call.Substring(5));
                        yield return null;
                        Require(late == null, "The late call was made.");
                        Remember();
                    }
                    else
                    {
                        refused = Make(step.call);
                        if (heard.Count != 0) heard.Add("/");
                    }
                    var effect = both[0];
                    var found = new Dictionary<string, string>
                    {
                        ["state"] = State(0),
                        ["time"] = effect ? Math.Round(effect.EffectTime * 60).ToString() : "0",
                        ["cpu"] = effect ? (effect.Statistics?.CpuParticles ?? 0).ToString() : "0", // an idle effect has no statistics
                        ["call"] = refused ? "refused" : "ok",
                        ["events"] = string.Join(" ", heard)
                    };
                    heard.Clear();
                    foreach (var field in fields.Where(field => step.expected[field] != "-" && found[field] != step.expected[field]))
                    {
                        wrong = true;
                        lines.Add($"{Table}({step.line}) {item.name}, {step.call}: {field} is '{found[field]}', not '{step.expected[field]}'");
                    }
                    lines.Add($"  found: do {step.call} | {found["state"]} time={found["time"]} cpu={found["cpu"]}{(refused ? " refused" : "")} | {found["events"]}");
                }
                if (wrong) report.AddRange(lines);
                foreach (var effect in both)
                    if (effect) UnityEngine.Object.DestroyImmediate(effect.gameObject);
                for (var frame = 0; frame < 2; ++frame) yield return null;
            }
        }

        // An editor's test can have no component of its own between the effects (0) and the shared world (32000).
        static void MakeLate()
        {
            if (late == null) return;
            var call = late;
            late = null;
            call();
            var world = World();
            world.enabled = true;
            typeof(LiberaFxSharedSimulation).GetMethod("LateUpdate", BindingFlags.NonPublic | BindingFlags.Instance).Invoke(world, null);
        }

        static LiberaFxSharedSimulation World() => Resources.FindObjectsOfTypeAll<LiberaFxSharedSimulation>().Single();

        static void AfterEveryLateUpdate(PlayerLoopSystem.UpdateFunction call)
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            var at = Array.FindIndex(loop.subSystemList, item => item.type == typeof(PreLateUpdate));
            Require(at >= 0, "Unity has another frame than this test knows.");
            loop.subSystemList[at].subSystemList = loop.subSystemList[at].subSystemList
                .Append(new PlayerLoopSystem { type = typeof(LiberaPlaybackTableVerification), updateDelegate = call }).ToArray();
            PlayerLoop.SetPlayerLoop(loop);
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static string State(int index) => !both[index] ? "deleted" :
            both[index].State.ToString().ToLowerInvariant() + (both[index].IsPaused ? "+paused" : "");

        // Returns whether the engine refused the call.
        static bool Make(string text)
        {
            var second = text.StartsWith("b.", StringComparison.Ordinal);
            var parts = (second ? text.Substring(2) : text).Split(':');
            var effect = both[second ? 1 : 0];
            if (!effect) return true;
            var result = NativeResult.Ok;
            switch (parts[0])
            {
                case "start": result = effect.Play(); break;
                case "stop": result = parts.Length > 1 ? effect.Stop(parts[1]) : effect.Stop(); break;
                case "finish": result = effect.Finish(); break;
                case "restart": result = effect.Restart(); break;
                case "pause": result = effect.Pause(); break;
                case "resume": result = effect.Resume(); break;
                case "signal": result = effect.SendSignal("Go"); break;
                case "prewarm": result = effect.Prewarm(); break;
                case "break": Set(effect, "timeScale", -1f); break; // the next frame cannot go on
                case "assign": effect.Package = Asset(parts[1]); break;
                case "delete": UnityEngine.Object.Destroy(effect.gameObject); break; // as a game does
            }
            Remember();
            return result != NativeResult.Ok;
        }

        static void Remember()
        {
            for (var index = 0; index < 2; ++index)
                if (both[index] && both[index].EffectId != 0 && !ids.ContainsKey(both[index].EffectId)) ids[both[index].EffectId] = (index, ++plays[index]);
        }

        static LiberaFxEffect Place(string package, int index)
        {
            var owner = new GameObject("Playback table " + index);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Set(effect, "playOnEnable", false);
            effect.Package = package == "none" ? null : Asset(package);
            effect.SignalReceived += item =>
            {
                Remember();
                Hear(index, "signal", "signal:" + item.Name, ids.TryGetValue(item.EffectId, out var sender) ? sender.play : 0);
            };
            // Neither the error nor the end carries the ID of its play: they belong to the oldest play that has not told its end.
            effect.Error += (_, message) =>
            {
                Set(effect, "timeScale", 1f); // "break" is over
                Hear(index, "error", "error", closed[index] + 1);
            };
            effect.Finished += reason => Hear(index, "finished", "finished:" + reason.ToString().ToLowerInvariant(), ++closed[index]);
            owner.SetActive(true);
            return effect;
        }

        static LiberaFxEffectAsset Asset(string package)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(Folder, "playback-" + package + ".lfxp")));
            return asset;
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void HearState(ulong effect, ulong instance, LiberaFxStateSignalType type, LiberaFxGoneReason reason)
        {
            Remember();
            if (instance != 0 || !ids.TryGetValue(effect, out var sender)) return;
            var why = reason == LiberaFxGoneReason.None ? "" : reason == LiberaFxGoneReason.OwnerGone ? ":owner" : ":" + reason.ToString().ToLowerInvariant();
            Hear(sender.index, "", type.ToString().ToLowerInvariant() + why, sender.play);
        }

        static void Hear(int index, string kind, string text, int play)
        {
            var second = index == 1 ? "b." : "";
            heard.Add($"{second}{text}#{play}@{now}({State(index)})");
            if (second + kind != handlerEvent) return;
            handlerEvent = null; // once
            heard.Add(Make(handlerCall) ? "call:refused" : "call:ok");
        }

        static List<Case> Read(string[] text)
        {
            var cases = new List<Case>();
            for (var number = 1; number <= text.Length; ++number)
            {
                var line = text[number - 1].Trim();
                if (line.Length == 0 || line[0] == '#') continue;
                if (!ReadLine(line, number, cases))
                    throw new InvalidDataException($"{Table}({number}): a line that this player does not know: {line}");
            }
            if (cases.Count == 0) throw new InvalidDataException(Table + " is empty.");
            return cases;
        }

        static string[] Words(string text) => text.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);

        static bool ReadLine(string line, int number, List<Case> cases)
        {
            var words = Words(line);
            if (words[0] == "case")
            {
                if (words.Length != 3 || !packages.Contains(words[2])) return false;
                cases.Add(new Case { name = words[1], package = words[2] });
                return true;
            }
            if (cases.Count == 0) return false;
            var item = cases[cases.Count - 1];
            switch (words[0])
            {
                case "on":
                    if (words.Length != 3 || !new[] { "finished", "signal", "error" }.Contains(words[1].StartsWith("b.") ? words[1].Substring(2) : words[1]) || !Known(words[2])) return false;
                    (item.handlerEvent, item.handlerCall) = (words[1], words[2]);
                    return true;
                case "do":
                    var columns = line.Split('|');
                    if (columns.Length != 3 || Words(columns[0]).Length != 2 || !Known(words[1])) return false;
                    var state = Words(columns[1]);
                    if (state.Length < 3 || state.Length > 4 || !states.Contains(state[0].Replace("+paused", "")) || !state[1].StartsWith("time=") ||
                        !state[2].StartsWith("cpu=") || state.Length == 4 && state[3] != "refused") return false;
                    var step = new Step { line = number, call = words[1] };
                    step.expected["state"] = state[0];
                    step.expected["time"] = state[1].Substring(5);
                    step.expected["cpu"] = state[2].Substring(4);
                    step.expected["call"] = state.Length == 4 ? "refused" : "ok";
                    step.expected["events"] = string.Join(" ", Words(columns[2]));
                    item.steps.Add(step);
                    return true;
                case "differs":
                    var equals = line.IndexOf('=');
                    var why = line.IndexOf(" : ", StringComparison.Ordinal);
                    if (words.Length < 4 || !engines.Contains(words[1]) || !int.TryParse(words[2], out var at) || at < 1 || at > item.steps.Count ||
                        equals < 0 || why < equals || !fields.Contains(words[3].Split('=')[0])) return false;
                    if (words[1] == Engine) item.steps[at - 1].expected[words[3].Split('=')[0]] = line.Substring(equals + 1, why - equals - 1).Trim();
                    return true;
                case "absent":
                    if (words.Length < 4 || !engines.Contains(words[1]) || words[2] != ":") return false;
                    item.absent |= words[1] == Engine;
                    return true;
                default: return false;
            }
        }

        static bool Known(string call)
        {
            if (call.StartsWith("late:", StringComparison.Ordinal))
                return !call.Contains("frame") && !call.StartsWith("late:late:", StringComparison.Ordinal) && Known(call.Substring(5));
            var parts = (call.StartsWith("b.", StringComparison.Ordinal) ? call.Substring(2) : call).Split(':');
            if (parts.Length == 2)
                return parts[0] == "stop" || parts[0] == "assign" && packages.Contains(parts[1]) || parts[0] == "frame" && int.TryParse(parts[1], out var count) && count > 0;
            return parts.Length == 1 && new[] { "start", "stop", "finish", "restart", "pause", "resume", "signal", "prewarm", "break", "delete" }.Contains(parts[0]);
        }
    }
}
