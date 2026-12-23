using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#390: a server without graphics (-nographics) plays effects and hears their Signals at the same steps as a game
    /// that draws. Both methods play the same table, one in a Unity without a graphics device; Godot's no_graphics_smoke has the
    /// same rows. What is heard is written as "step:Signal" and "step:state", the step from the effect's own time.</summary>
    [InitializeOnLoad]
    public static class LiberaNoGraphicsVerification
    {
        sealed class Row
        {
            public string file, action;
            public Vector3? value;
            public int actAfter, steps;
            public string heard;
            public bool needsBindings; // with graphics Unity plays its GPU parts only with their imported kernels
            public LiberaFxEffect effect;
            public LiberaFxEffectState state;
            public int step; // of the last frame that advanced it
            public readonly List<string> list = new List<string>();
            public readonly List<string> errors = new List<string>();
        }

        const string Key = "LiberaNoGraphicsVerification.Active"; // "" off, else the graphics it must have
        static readonly Row[] rows =
        {
            new Row { file = "effect-node/scope-life", steps = 45, heard = "12:innerGone 16:played 30:heldEnded 36:outerGone 41:afterGone" },
            new Row { file = "gameio/SignalBindings", actAfter = 4, action = "Ping", steps = 10, heard = "1:One 1:Two 5:Pong" },
            new Row { file = "gameio/RootGameIo", actAfter = 4, action = "trigger", steps = 10, heard = "5:finished" },
            new Row { file = "gameio/StartSignalOver", steps = 5, heard = "1:born 1:Finished" },
            new Row { file = "batch/ElementHits", actAfter = 4, action = "HitFire", value = new Vector3(1, 0, 0), steps = 40, heard = "" }, // its hit is made of sprites
            new Row { file = "finish/finish-cpu-rockets", actAfter = 30, action = "finish", steps = 150, heard = "31:Ending 120:Finished" },
            // GPU particles and a fluid: only they do not run. The effect waits for them by time.
            new Row { file = "finish/finish-auto", steps = 40, heard = "1:Ending 32:finished 32:Finished", needsBindings = true },
            new Row { file = "finish/finish-gpu-rockets-auto", steps = 250, heard = "1:Ending 245:Finished", needsBindings = true },
            new Row { file = "f2d/cold-fuel", steps = 20, heard = "", needsBindings = true },
            // Reads the Scene Depth, so a run without graphics warns: once, however often it plays.
            new Row { file = "sd/cpu-scene-depth-hit", steps = 20, heard = "1:hit" },
            new Row { file = "sd/cpu-scene-depth-hit", steps = 20, heard = "1:hit" }
        };
        const string Warning = "LiberaFx: sd/cpu-scene-depth-hit: There is no graphics device, so these values from the GPU stay empty: Scene Depth. " +
            "An output that depends on them sends 0 or \"no hit\". The outputs of this effect: hit.";
        static readonly List<string> warnings = new List<string>();
        static bool None => SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null;
        static IEnumerable<Row> Rows => rows.Where(row => None || !row.needsBindings);
        static int lastFrame, frames;
        static int drawn; // the most scene objects that one row made to draw with
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "no-graphics-verification.txt");

        static LiberaNoGraphicsVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Begin("none");
        public static void RunDrawn() => Begin("some");

        static void Begin(string graphics)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetString(Key, graphics);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange change)
        {
            var graphics = SessionState.GetString(Key, "");
            if (graphics.Length == 0 || change != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Require(None == (graphics == "none"), "The graphics device: " + SystemInfo.graphicsDeviceType);
                Time.captureFramerate = 60; // every frame advances an effect by exactly 1/60 s
                new GameObject("Camera").AddComponent<Camera>().transform.position = new Vector3(0, 0, -8);
                Application.logMessageReceived += (message, _, _) => { if (message.Contains("no graphics device")) warnings.Add(message); };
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
                if (++frames < 3) return; // until frames have the length set above
                if (frames == 3) { foreach (var row in Rows) Play(row); return; }
                foreach (var row in Rows) Look(row);
                if (frames <= 3 + Rows.Max(row => row.steps)) return;
                EditorApplication.update -= Next;
                var wrong = Rows.Where(row => string.Join(" ", row.list) != row.heard || row.errors.Count != 0)
                    .Select(row => row.file + ": heard '" + string.Join(" ", row.list) + "', not '" + row.heard + "' " + string.Join("; ", row.errors)).ToArray();
                Require(wrong.Length == 0, string.Join("\n", wrong));
                Require(drawn == 0 == None, "Objects made to draw: " + drawn);
                Require(warnings.SequenceEqual(None ? new[] { Warning } : new string[0]), "Warnings: " + string.Join("\n", warnings));
                RefuseWithoutEnd();
                File.WriteAllText(ResultPath, "PASS: effects play and send their Signals, graphics " + SystemInfo.graphicsDeviceType + "\n");
                End(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; End(error); }
        }

        static void Play(Row row)
        {
            var owner = new GameObject(row.file);
            owner.SetActive(false);
            row.effect = owner.AddComponent<LiberaFxEffect>();
            Set(row.effect, "playOnEnable", false);
            Set(row.effect, "useSharedSimulation", false); // every frame is done when this script looks
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.name = row.file;
            asset.SetPackageBytes(Bytes(row.file));
            row.effect.Package = asset;
            row.effect.SignalReceived += item => row.list.Add(StepOf(row) + ":" + item.Name);
            row.effect.Error += (_, message) => row.errors.Add(message);
            owner.SetActive(true);
            row.effect.Play();
            row.state = row.effect.State;
            if (row.state != LiberaFxEffectState.Playing) row.list.Add("0:" + row.state);
        }

        static byte[] Bytes(string file) => File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXTURES"), file + ".lfxp"));

        // GPU particles that live forever in an effect that ends when idle: refused with and without graphics
        // (LiberaFinishVerification has the check with graphics).
        static void RefuseWithoutEnd()
        {
            if (!None) return;
            var bytes = Bytes("finish/finish-forever");
            bytes[28] = 1; // End automatically when idle
            var owner = new GameObject("without an end");
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Set(effect, "playOnEnable", false);
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            effect.Package = asset;
            owner.SetActive(true);
            Require(effect.Play() != NativeResult.Ok && effect.LastError.Contains("no known longest lifetime"), "An effect without an end is refused: " + effect.LastError);
        }

        // The frame being advanced: Play is step 0, and each frame after it one more.
        static int StepOf(Row row) => row.step + 1;

        static void Look(Row row)
        {
            if (++row.step > row.steps) return;
            if (row.effect.State != row.state) row.list.Add(row.step + ":" + (row.state = row.effect.State));
            drawn = Math.Max(drawn, row.effect.transform.childCount);
            if (row.step != row.actAfter) return;
            var result = row.action == "finish" ? row.effect.Finish()
                : row.value.HasValue ? row.effect.SendSignal(row.action, row.value.Value) : row.effect.SendSignal(row.action);
            Require(result == NativeResult.Ok, row.file + " takes " + row.action + ": " + result);
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void End(Exception error)
        {
            SessionState.EraseString(Key);
            if (error != null)
            {
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
                Debug.LogException(error);
            }
            EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
