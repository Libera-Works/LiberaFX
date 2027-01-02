using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #579: nobody in a running game notices the hidden play of Prewarm. In Play mode, beside an effect of the game and with a budget of
    /// one effect, each loud package is first played as Prewarm does and then as the game does. What the game can see, hear or count is read
    /// one by one (Read): during the hidden play, right after it and in the next frames nothing of it may change, and each of them has to
    /// change in the game's own play of at least one package, or this test looks at nothing. Some come late, when the graphics card has
    /// answered: a package plays until its own one is there, for ten seconds at most, and at the end all packages play hidden once more and
    /// are watched for as long as the slowest of those plays took. What an effect tells through its own Game I/O is Core's test RehearsalTests.
    /// Env: LIBERAFX_UNITY_LOUD_PACKAGES (files, with ;, each with = and what its play has to change, if it is there for that),
    /// LIBERAFX_UNITY_LOUD_GLOBALS (the list of Global Signals). Built-in pipeline.
    /// Run LiberaFx.Unity.Editor.LiberaPrewarmSilenceVerification.Run (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPrewarmSilenceVerification
    {
        const string Key = "LiberaPrewarmSilenceVerification.Active";
        const int Hidden = 4, Played = 40, Rest = 10; // frames
        const double Patience = 10; // seconds
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "prewarm-silence-verification.txt");
        static readonly List<string> problems = new List<string>();
        static readonly SortedDictionary<string, string> changedBy = new SortedDictionary<string, string>(StringComparer.Ordinal);
        static readonly LiberaFxSharedNameList noTag = new LiberaFxSharedNameList();
        static (string path, string waitsFor)[] packages;
        static Queue<(string path, string waitsFor)> files;
        static bool lastRound;
        static string waitsFor;
        static double playedAt, longest;
        static LiberaFxEffect neighbour, like;
        static Camera game, view;
        static Dictionary<string, string> before;
        static int states, signals, startFrame, pictures;
        static bool inHiddenPlay;

        static LiberaPrewarmSilenceVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureDeltaTime = 1f / 30; // the frames of this test are shorter than a game's
                packages = Variable("LIBERAFX_UNITY_LOUD_PACKAGES").Split(';').Select(item => item.Split('=')).Select(item => (item[0], item.ElementAtOrDefault(1))).ToArray();
                files = new Queue<(string, string)>(packages);
                Require(LiberaFxGlobals.SetList(LiberaFxGlobalList.Convert(File.ReadAllText(Variable("LIBERAFX_UNITY_LOUD_GLOBALS")))) == NativeResult.Ok, "The list of globals");
                Require(LiberaFxRuntimeProfile.SetText("[limits]\nbudgetEffects = 1\n", out var error), "Profile: " + error);
                LiberaFxGlobals.StateSignal += (_, _, _, _) => ++states;
                LiberaFxGlobals.SignalReceived += _ => ++signals;
                game = new GameObject("Game camera") { tag = "MainCamera" }.AddComponent<Camera>();
                game.transform.position = new Vector3(0, 1, -6);
                view = LiberaFxPrewarm.MakeView(game);
                neighbour = Owner(packages[0].path, "Neighbour", new Vector3(0, 0, 40)); // the farthest: what else plays takes its place in the budget
                Require(neighbour.Play() == NativeResult.Ok, "The neighbour: " + neighbour.LastError);
                Camera.onPreCull += Look;
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // Everything that the game can learn of effects, by its name.
        static Dictionary<string, string> Read()
        {
            var modules = new List<NativePostProcessModule>();
            LiberaFxPostProcess.CollectModules(game, modules);
            LiberaFxSharedSimulation.QueryFields(noTag, (uint)LiberaFieldMatch.NoneOfTheTags, (uint)LiberaFieldCombine.Add, Vector3.up, out var field);
            var pools = LiberaFxPreparedPools.Statistics;
            return new Dictionary<string, string>
            {
                ["State Signals, which sound listens to"] = states.ToString(),
                ["Global Signals"] = signals.ToString(),
                ["lights"] = Resources.FindObjectsOfTypeAll<Light>().Length.ToString(),
                ["decals"] = Resources.FindObjectsOfTypeAll<Transform>().Count(item => item.name.StartsWith("Libera FX decal", StringComparison.Ordinal)).ToString(),
                ["game tags"] = LiberaFxGameTags.Find(Array.Empty<string>()).Count.ToString(),
                ["post process"] = modules.Count.ToString(),
                ["World Fields"] = field.count.ToString(),
                ["effects of the game's stage"] = (LiberaFxStage.GameInUse?.ItemCount ?? 0).ToString(),
                ["prepared pools"] = pools.Active + " of " + pools.Hosts,
                ["the limit of playing effects"] = LiberaFxSharedSimulation.HiddenByBudget(neighbour.transform) ? "the neighbour is hidden" : "the neighbour is seen",
                ["random numbers"] = JsonUtility.ToJson(LiberaFxRandom.State)
            };
        }

        static void Look(Camera camera)
        {
            if (!inHiddenPlay) return;
            ++pictures;
            if (camera != view) problems.Add(like.name + ": the camera " + camera.name + " draws during the hidden play.");
            Compare("during", "lights", "decals"); // those are there, for the hidden camera alone
        }

        static void Compare(string when, params string[] allowed)
        {
            foreach (var item in Read())
                if (item.Value != before[item.Key] && !allowed.Contains(item.Key))
                    problems.Add($"{(like ? like.name : "All")}: {item.Key} changed {when} the hidden play, from {before[item.Key]} to {item.Value}");
        }

        static void Check()
        {
            try
            {
                var frame = Time.frameCount - startFrame;
                if (!like)
                {
                    if (frame < Rest) return;
                    if (files.Count == 0) { LastRound(); return; }
                    string path;
                    (path, waitsFor) = files.Dequeue();
                    PlayHidden(path);
                    startFrame = Time.frameCount;
                    return;
                }
                if (frame <= Hidden) Compare("in a frame after");
                if (frame == Hidden)
                {
                    playedAt = Time.realtimeSinceStartupAsDouble;
                    Require(like.Play() == NativeResult.Ok, like.name + ": " + like.LastError);
                }
                if (frame <= Hidden) return;
                foreach (var item in Read())
                    if (item.Value != before[item.Key]) changedBy[item.Key] = like.name;
                var seconds = Time.realtimeSinceStartupAsDouble - playedAt;
                var waits = waitsFor != null && !changedBy.ContainsKey(waitsFor);
                if (frame < Hidden + Played || waits && seconds < Patience) return;
                if (waits) problems.Add($"{like.name}: {waitsFor} did not change in {Patience} seconds of the game's own play");
                longest = Math.Max(longest, seconds);
                UnityEngine.Object.Destroy(like.gameObject);
                like = null;
                startFrame = Time.frameCount;
            }
            catch (Exception error) { Finish(error); }
        }

        static void PlayHidden(string path)
        {
            like = Owner(path, null, Vector3.zero);
            before = Read();
            pictures = 0;
            inHiddenPlay = true;
            var problem = LiberaFxEffect.Rehearse(like, view);
            inHiddenPlay = false;
            Require(problem == null && pictures != 0, like.name + " played hidden: " + problem + ", " + pictures + " pictures");
            Compare("right after");
        }

        static void LastRound()
        {
            if (!lastRound)
            {
                lastRound = true;
                foreach (var (path, _) in packages) PlayHidden(path);
                playedAt = Time.realtimeSinceStartupAsDouble;
                like = null;
                return;
            }
            Compare("later than");
            if (Time.realtimeSinceStartupAsDouble - playedAt >= longest) Finish(null);
        }

        static LiberaFxEffect Owner(string path, string name, Vector3 place)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.name = Path.GetFileNameWithoutExtension(path);
            var bytes = File.ReadAllBytes(path);
            bytes[21] |= 0x80;
            bytes[22] |= 2; // it takes its seed from the game (LbSpawnablePackage.h)
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name ?? asset.name);
            owner.SetActive(false);
            owner.transform.position = place;
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure: " + effect.LastError);
            effect.GameTags = new[] { "Loud" };
            owner.SetActive(true);
            return effect;
        }

        static string Variable(string name) => Environment.GetEnvironmentVariable(name) is { Length: > 0 } value ? value : throw new InvalidOperationException("Set " + name + ".");
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            Camera.onPreCull -= Look;
            SessionState.EraseBool(Key);
            if (error == null)
                foreach (var item in Read().Keys)
                    if (!changedBy.ContainsKey(item)) problems.Add("No package changes this in the game's own play, so nothing was tested: " + item);
            var good = error == null && problems.Count == 0;
            File.WriteAllText(ResultPath, (good ? $"PASS: nobody notices Prewarm, watched for {longest:F3} s\n" : "FAIL: " + error + "\n" + string.Join("\n", problems.Distinct()) + "\n") +
                string.Join("\n", changedBy.Select(item => "seen in the game's own play: " + item.Key + ", by " + item.Value)) + "\n");
            LiberaFxRuntimeProfile.SetText("", out _);
            Time.captureDeltaTime = 0;
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(good ? 0 : 1);
        }
    }
}
