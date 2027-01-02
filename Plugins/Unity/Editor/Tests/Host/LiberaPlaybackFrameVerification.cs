using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #574 (docs/design/playback-object.md §3 and §4), as Godot's playback_frame_smoke: the events come after the advance and before the
    /// picture of the same frame, and the game's code may do anything, also while the effects are drawn. A frame allocates nothing.
    /// Fixtures: LIBERAFX_UNITY_FIXTURES with fixed-step/playback-pair.lfxp (a Signal in its first frame), fixed-step/playback-loop.lfxp,
    /// and samples/ReferenceFire.lfxp (only draws).
    /// Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPlaybackFrameVerification
    {
        const string Key = "LiberaPlaybackFrameVerification.Active";
        const int Size = 96;
        const BindingFlags Any = BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Instance;
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static Camera camera;
        static IEnumerator<object> script;
        static int lastFrame;
        static bool keepsPictures;
        static string report = "";
        static readonly Dictionary<int, Texture2D> pictures = new Dictionary<int, Texture2D>(); // by frame

        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "playback-frame-verification.txt");

        static LiberaPlaybackFrameVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureFramerate = 60;
                camera = new GameObject("Playback frame camera") { tag = "MainCamera" }.AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -6);
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                AfterEveryLateUpdate(KeepPicture);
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
                File.WriteAllText(ResultPath, "PASS: the game's code in a frame reaches its picture, ends its world, steps and destroys effects; a frame allocates nothing; what comes and goes is not made again\n" + report);
                End(null);
            }
            catch (Exception error) { End(error); }
        }

        static void End(Exception error)
        {
            EditorApplication.update -= Next;
            PlayerLoop.SetPlayerLoop(PlayerLoop.GetDefaultPlayerLoop());
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null)
            {
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
                Debug.LogException(error);
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }

        static IEnumerator<object> Script()
        {
            for (var frame = 0; frame < 2; ++frame) yield return null; // until frames have the length set above
            foreach (var part in new[] { ReachesThePicture(), EndsTheWorld(), StepsByHand(), DestroysWhileDrawing(), AllocatesNothing(), ComesAndGoes() })
            {
                while (part.MoveNext()) yield return null;
                foreach (var effect in effects) if (effect) Object.DestroyImmediate(effect.gameObject);
                effects.Clear();
                yield return null;
            }
        }

        // The handler of one effect moves a box and stops another effect: the picture of that frame shows both.
        static IEnumerator<object> ReachesThePicture()
        {
            var box = GameObject.CreatePrimitive(PrimitiveType.Cube);
            box.GetComponent<MeshRenderer>().sharedMaterial = new Material(Shader.Find("Unlit/Color")) { color = Color.blue };
            box.transform.position = new Vector3(0, 1, -100); // behind the camera
            var drawn = Place("samples/ReferenceFire");
            Require(drawn.Play() == NativeResult.Ok, "The fire plays: " + drawn.LastError);
            for (var frame = 0; frame < 59; ++frame) yield return null;
            keepsPictures = true;
            yield return null;
            var before = Light(pictures[pictures.Keys.Max()]);
            Require(before.r > 1 && before.b < before.r, "The first effect is drawn: " + before);
            var told = -1;
            var second = Place("fixed-step/playback-pair");
            second.SignalReceived += _ =>
            {
                if (told >= 0) return;
                told = Time.frameCount;
                drawn.Stop();
                box.transform.position = new Vector3(0, 1, 0);
            };
            Require(second.Play() == NativeResult.Ok, "The second plays: " + second.LastError);
            for (var frame = 0; frame < 10 && told < 0; ++frame) yield return null;
            keepsPictures = false;
            Require(told >= 0 && pictures.ContainsKey(told), "A picture of the frame of the handler: " + told);
            LiberaTestCapture.Save(pictures[told], "handler");
            var after = Light(pictures[told]);
            Require(after.b > 1, "The box that the handler moved is in it: " + after);
            Require(after.r < .1f, "The effect that the handler stopped is not: " + after + ", before " + before);
            Object.DestroyImmediate(box);
        }

        // The effects go on in a new one, and what was not told yet comes with its next frame.
        static IEnumerator<object> EndsTheWorld()
        {
            var first = Place("fixed-step/playback-pair");
            var second = Place("fixed-step/playback-pair");
            var heard = new List<string>();
            first.SignalReceived += item =>
            {
                heard.Add("first " + item.Name);
                if (heard.Count == 1) Object.DestroyImmediate(World().gameObject);
            };
            second.SignalReceived += item => heard.Add("second " + item.Name);
            Require(first.Play() == NativeResult.Ok && second.Play() == NativeResult.Ok, "Both play.");
            for (var frame = 0; frame < 4; ++frame) yield return null;
            Require(string.Join(", ", heard) == "first born, first heard, second born, second heard", "Every Signal once, in its order: " + string.Join(", ", heard));
            Require(World() && first.IsPlaying && second.IsPlaying, "Both go on in a new world.");
            var time = first.EffectTime;
            yield return null;
            Require(first.EffectTime > time, "With their time.");
        }

        // What a step by hand inside a handler sends comes after the handler.
        static IEnumerator<object> StepsByHand()
        {
            var first = Place("fixed-step/playback-pair");
            var second = Place("fixed-step/playback-pair");
            var heard = new List<string>();
            var stepped = NativeResult.NotReady;
            var time = 0d;
            first.SignalReceived += item =>
            {
                heard.Add(item.Name);
                if (item.Name != "born") return;
                second.Play();
                stepped = second.StepAlone(0.5);
                time = second.EffectTime;
                heard.Add("stepped");
            };
            second.SignalReceived += item => heard.Add("second " + item.Name);
            Require(first.Play() == NativeResult.Ok, "The first plays: " + first.LastError);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(stepped == NativeResult.Ok && Math.Abs(time - 0.5) < 1e-6, "A step inside a handler: " + stepped + ", " + time);
            Require(string.Join(", ", heard) == "born, stepped, heard, second born, second heard", "One handler at a time: " + string.Join(", ", heard));
        }

        // Drawing calls the game too: here its listener of the log, as an effect fails between the others. A component beside the effect
        // (OnTransformChildrenChanged) or a render pipeline of the game are the same.
        static IEnumerator<object> DestroysWhileDrawing()
        {
            var first = Place("samples/ReferenceFire");
            var second = Place("samples/ReferenceFire");
            var third = Place("samples/ReferenceFire");
            var fourth = Place("fixed-step/playback-loop");
            foreach (var effect in effects) Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            var result = NativeResult.Ok;
            var done = 0;
            var time = 0d;
            void Log(string message, string trace, LogType type)
            {
                if (type != LogType.Error || !message.Contains(" does not play: ") || done++ != 0) return;
                Object.DestroyImmediate(second.gameObject);
                third.Restart();
                result = third.StepAlone(0.5);
                time = fourth.EffectTime;
            }
            Application.logMessageReceived += Log;
            // No content fails in the middle (#581), so the draw gets a time that cannot be.
            var hidden = BindingFlags.Instance | BindingFlags.NonPublic;
            var scope = typeof(LiberaFxEffect).GetField("rootRenderScope", hidden).GetValue(first);
            scope.GetType().GetField("previousLocalTime", hidden).SetValue(scope, double.PositiveInfinity);
            for (var frame = 0; frame < 60 && done == 0; ++frame) yield return null;
            Application.logMessageReceived -= Log;
            Require(done == 1 && first.State == LiberaFxEffectState.Failed, "The first effect failed, and the log said it once: " + done + ", " + first.State);
            Require(result == NativeResult.Busy && third.EffectTime < 0.4, "A step by hand is refused meanwhile: " + result + ", " + third.EffectTime);
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(!second && third.IsPlaying && fourth.IsPlaying && string.IsNullOrEmpty(third.LastError + fourth.LastError), "The others go on.");
            Require(third.EffectTime > 0 && third.EffectTime < 0.4 && fourth.EffectTime > time, "Each with its time: " + third.EffectTime + ", " + fourth.EffectTime);
        }

        // The whole frame of the effects, with time that passes: every LateUpdate, the advance, the draws and the listeners.
        static IEnumerator<object> AllocatesNothing()
        {
            for (var index = 0; index < 4; ++index)
            {
                var effect = Place("fixed-step/playback-loop");
                effect.Finished += _ => { };
                effect.Error += (_, __) => { };
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            }
            LiberaFxGlobals.StateSignal += Hear;
            for (var frame = 0; frame < 10; ++frame) yield return null;
            var frameOf = effects.Select(effect => LateUpdateOf(effect)).Append(LateUpdateOf(World())).ToArray();
            var time = effects[0].EffectTime;
            Action frames = () =>
            {
                for (var frame = 0; frame < 10; ++frame)
                    foreach (var each in frameOf) each();
            };
            frames();
            var allocated = LiberaManagedAllocations.Count(frames);
            LiberaFxGlobals.StateSignal -= Hear;
            Require(Math.Abs(effects[0].EffectTime - time - 20 / 60d) < 1e-4, "Twenty frames were played: " + (effects[0].EffectTime - time));
            Require(allocated == 0, "Ten frames of four effects allocate nothing, not " + allocated + " objects.");
        }

        // #388: an object that plays one effect after the other. The drawers of its sprites stay, those of its Spawnable Groups too: each play has the
        // pictures of the first, frames in which instances begin and end allocate nothing, and a start allocates only what Play itself needs.
        static IEnumerator<object> ComesAndGoes()
        {
            const int ObjectsOfAPlay = 4, Frames = 90;
            // A procedural resource of the dust has values that change, so its drawers are made anew (docs/design/limits-and-costs.md): only what it shows is asked.
            foreach (var (file, stays) in new[] { ("direct-sprite", true), ("samples/FootstepDust", false), ("samples/Fireworks", true) })
            {
                var effect = Place(file);
                effect.Seed = 7;
                var first = new List<Color[]>();
                var lit = 0f;
                for (var play = 0; play < 3; ++play)
                {
                    Require(effect.Play() == NativeResult.Ok, file + " plays: " + effect.LastError);
                    for (var frame = 0; frame < Frames; ++frame)
                    {
                        yield return null;
                        if (frame % 11 != 0) continue;
                        var picture = LiberaVisualScene.Capture(camera, Size, Size, "come-and-go");
                        var pixels = picture.GetPixels();
                        Object.DestroyImmediate(picture);
                        lit = Math.Max(lit, pixels.Sum(pixel => pixel.r + pixel.g + pixel.b));
                        if (play == 0) first.Add(pixels);
                        else Require(pixels.SequenceEqual(first[frame / 11]), file + ": play " + (play + 1) + " has another picture in frame " + frame + ".");
                    }
                    Require(effect.RenderStatistics.activeSubmissions < 200, file + ": submissions pile up: " + effect.RenderStatistics.activeSubmissions);
                    effect.Stop();
                    Require(effect.RestingScopesForTest > 0 == stays, file + ": drawers that stay for the next play: " + effect.RestingScopesForTest);
                    yield return null; // a batch that it was in lets go in the next LateUpdate, before anything is drawn
                    Require(effect.RenderStatistics.activeSubmissions == 0, file + ": something is drawn after Stop.");
                }
                Require(lit > 1, file + " is seen: " + lit);

                if (!stays) continue;

                // The same once more, with every frame counted: the instances begin and end in them.
                var resting = effect.RestingScopesForTest;
                var frameOf = new[] { LateUpdateOf(effect), LateUpdateOf(World()) };
                Action frames = () =>
                {
                    for (var frame = 0; frame < Frames; ++frame)
                        foreach (var each in frameOf) each();
                };
                if (effect != effects[0])
                {
                    // The draws that its instances share go when nothing is drawn at all (docs/design/draw-batching.md §5a), so another effect plays beside it.
                    Require(effects[0].Play() == NativeResult.Ok, "The one beside it plays: " + effects[0].LastError);
                    effect.Play();
                    frames();
                    effect.Stop();
                    yield return null;
                }
                effect.Play();
                var inFrames = LiberaManagedAllocations.Count(frames);
                effect.Stop();
                Require(effect.RestingScopesForTest == resting, file + ": drawers that stay: " + resting + ", then " + effect.RestingScopesForTest);
                Action start = () =>
                {
                    effect.Play();
                    effect.Stop();
                };
                start();
                var inStart = LiberaManagedAllocations.Count(start);
                report += file + ": " + inFrames + " allocations in " + Frames + " frames with births and ends, " + inStart + " for a start and a stop\n";
                Require(inFrames == 0, file + ": " + inFrames + " allocations in the frames of a play that is not the first.");
                Require(inStart <= ObjectsOfAPlay, file + ": " + inStart + " allocations for a start and a stop.");

                effects[0].Stop();

                // Another effect on the same object: nothing of the last one stays.
                effect.Package = effects[0].Package;
                Require(effect.Play() == NativeResult.Ok, "The other effect plays: " + effect.LastError);
                Require(effect.RestingScopesForTest == 0 || effect == effects[0], file + ": a drawer of the last effect is still there.");
                effect.Stop();
                yield return null;
            }
        }

        static void Hear(ulong effect, ulong instance, LiberaFxStateSignalType type, LiberaFxGoneReason reason) { }

        static Action LateUpdateOf(MonoBehaviour target) => (Action)Delegate.CreateDelegate(typeof(Action), target, target.GetType().GetMethod("LateUpdate", Any));

        static LiberaFxSharedSimulation World() => Resources.FindObjectsOfTypeAll<LiberaFxSharedSimulation>().FirstOrDefault();

        static LiberaFxEffect Place(string file)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXTURES"), file + ".lfxp")));
            var owner = new GameObject(file);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            typeof(LiberaFxEffect).GetField("playOnEnable", Any).SetValue(effect, false);
            effect.Package = asset;
            owner.SetActive(true);
            effects.Add(effect);
            return effect;
        }

        // The scripts of the frame are done, and Unity would draw now.
        static void KeepPicture()
        {
            if (keepsPictures) pictures[Time.frameCount] = LiberaVisualScene.Capture(camera, Size, Size, "playback-frame");
        }

        static void AfterEveryLateUpdate(PlayerLoopSystem.UpdateFunction call)
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            var at = Array.FindIndex(loop.subSystemList, item => item.type == typeof(PreLateUpdate));
            Require(at >= 0, "Unity has another frame than this test knows.");
            loop.subSystemList[at].subSystemList = loop.subSystemList[at].subSystemList
                .Append(new PlayerLoopSystem { type = typeof(LiberaPlaybackFrameVerification), updateDelegate = call }).ToArray();
            PlayerLoop.SetPlayerLoop(loop);
        }

        // The sum of each channel over the picture.
        static Color Light(Texture2D picture)
        {
            var sum = Color.clear;
            foreach (var pixel in picture.GetPixels()) sum += pixel;
            return sum;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
