#if LIBERA_UNITY_TIMELINE
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Playables;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #287, #449: the sample for effects in animations that the package ships plays for one round in Play Mode, at 60, 30 and 47 frames a
    /// second. What has to happen when is the table in the figure's file (Humanoid.glb, written by Tools/HumanoidModel/events.py):
    /// every landing of a foot starts its dust once, in that frame, on the ground where the foot is then, and nothing else starts dust;
    /// every cut starts the trail once and ends it at its end; each frame in between adds one particle, in the middle of the blade as it
    /// is drawn in that frame, with the direction of the blade. When the sample is out of date: Tools/Write-AnimationSamples.py.
    /// LIBERAFX_UNITY_SAMPLE_FIXTURES: the folder with Humanoid.glb.
    /// LIBERAFX_ANIMATION_FILM: a folder; every frame of the first two rates is saved there as a picture.
    /// Run LiberaFx.Unity.Editor.LiberaAnimationSampleVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaAnimationSampleVerification
    {
        const string Key = "LiberaAnimationSampleVerification.Active";
        const string TrailParticles = "605142ee-72c5-43ad-98e5-99b95181203c"; // "Blade" in SwordTrail.lfxproj, whose ids stay when it is written again
        const float HalfBlade = 0.45f, BesideFoot = 0.16f;
        static IEnumerator script;
        static int lastFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "animation-sample-verification.txt");

        static LiberaAnimationSampleVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try
            {
                // What Import in the Package Manager does: a copy of the folder in Assets.
                var target = LiberaAnimationSampleWriter.Folder.TrimEnd('/');
                AssetDatabase.DeleteAsset(target);
                FileUtil.CopyFileOrDirectory(Application.dataPath + "/LiberaFx/Samples~/" + LiberaAnimationSampleWriter.SceneName, target);
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                EditorSceneManager.OpenScene(LiberaAnimationSampleWriter.Folder + LiberaAnimationSampleWriter.SceneName + ".unity");
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error) { End(error); }
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            script = Script();
            lastFrame = Time.frameCount;
            EditorApplication.update += Next;
        }

        static void Next()
        {
            if (Time.frameCount == lastFrame) return;
            lastFrame = Time.frameCount;
            try { if (script.MoveNext()) return; }
            catch (Exception error) { EditorApplication.update -= Next; End(error); return; }
            EditorApplication.update -= Next;
            End(null);
        }

        static IEnumerator Script()
        {
            var table = LiberaHumanoidTable.Read(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SAMPLE_FIXTURES"), "Humanoid.glb"));
            var film = Environment.GetEnvironmentVariable("LIBERAFX_ANIMATION_FILM");
            var report = "";
            foreach (var rate in new[] { 60, 30, 47 })
            {
                Time.captureFramerate = rate;
                var director = UnityEngine.Object.FindAnyObjectByType<PlayableDirector>();
                Require(director.playOnAwake, "The show plays by itself.");
                foreach (var effect in UnityEngine.Object.FindObjectsByType<LiberaFxEffect>(FindObjectsSortMode.None)) effect.Stop();
                director.Stop();
                yield return null;
                var pictures = string.IsNullOrEmpty(film) || rate == 47 ? null : new Film(Path.Combine(film, rate.ToString()));
                var round = new Round(table, director, rate);
                director.time = 0;
                director.Play();
                director.Evaluate();
                for (var frame = 0; frame < 1000; ++frame)
                {
                    yield return null;
                    if (!round.Look()) break;
                    pictures?.Shoot(frame);
                }
                report += round.Compare();
            }
            File.WriteAllText(ResultPath, report + "PASS: Unity animation sample: each landing has its dust and each cut its trail, on the blade\n");
        }

        sealed class Round
        {
            readonly LiberaHumanoidTable table;
            readonly PlayableDirector director;
            readonly int rate;
            readonly Transform hand, tip;
            readonly Dictionary<string, Transform> bones;
            readonly LiberaFxEffect trail;
            readonly LiberaFxEffect[] dust;
            readonly Dictionary<LiberaFxEffect, double> times = new Dictionary<LiberaFxEffect, double>();
            readonly List<(double Time, Vector3 Place, float Size, float Left, float Right)> landed = new List<(double, Vector3, float, float, float)>();
            readonly List<double[]> cuts = new List<double[]>();
            readonly byte[] id = new NativeSignal(TrailParticles).Id;
            HashSet<ulong> known = new HashSet<ulong>();
            double before;
            float worst, tilt;
            int wrong;

            internal Round(LiberaHumanoidTable table, PlayableDirector director, int rate)
            {
                this.table = table;
                this.director = director;
                this.rate = rate;
                var figure = GameObject.Find("Figure");
                bones = figure.GetComponentsInChildren<Transform>().GroupBy(bone => bone.name).ToDictionary(group => group.Key, group => group.First());
                hand = bones[table.TheBlade.bone];
                tip = bones[table.TheBlade.tip];
                var effects = figure.GetComponentsInChildren<LiberaFxEffect>();
                trail = effects.Single(effect => effect.name == "Trail");
                dust = effects.Where(effect => effect != trail).ToArray();
            }

            // The frame before this call is drawn: what it drew is still in the scene.
            internal bool Look()
            {
                var now = director.time;
                if (now < before) return false;
                before = now;
                foreach (var effect in dust)
                {
                    var time = effect.IsPlaying ? effect.EffectTime : -1;
                    if (time >= 0 && (!times.TryGetValue(effect, out var last) || last < 0 || time < last))
                    {
                        var place = effect.transform.position;
                        landed.Add((now, place, effect.transform.lossyScale.x, Beside("l", place), Beside("r", place)));
                    }
                    times[effect] = time;
                }

                var cutting = trail.State == LiberaFxEffectState.Playing;
                if (cutting && (cuts.Count == 0 || cuts[^1][1] >= 0)) cuts.Add(new[] { now, -1.0 });
                if (!cutting && cuts.Count > 0 && cuts[^1][1] < 0) cuts[^1][1] = now;
                var along = (tip.position - hand.position).normalized;
                var there = new HashSet<ulong>();
                var born = 0;
                if (trail.InspectCpuParticleCount(id, out var count) != NativeResult.Ok) count = 0;
                for (var index = 0u; index < count; ++index)
                {
                    if (trail.InspectCpuParticle(id, index, out var particle) != NativeResult.Ok) continue;
                    there.Add(particle.Id);
                    if (known.Contains(particle.Id)) continue;
                    ++born;
                    var place = trail.EffectPositionToWorld(new Vector3(particle.PositionX, particle.PositionY, particle.PositionZ));
                    worst = Mathf.Max(worst, Vector3.Distance(place, tip.position - along * HalfBlade));
                    tilt = Mathf.Max(tilt, Vector3.Angle(new Vector3(particle.ColorR, particle.ColorG, particle.ColorB), along));
                }
                known = there;
                if (born != (cutting ? 1 : 0)) ++wrong;
                return true;
            }

            float Beside(string side, Vector3 place)
            {
                var away = (bones["foot_" + side].position + bones["toes_" + side].position) / 2 - place;
                away.y = 0;
                return away.magnitude;
            }

            internal string Compare()
            {
                var told = $"{rate} frames a second: {landed.Count} landings, {cuts.Count} cuts; particles at most {worst * 1000:0.0} mm from the middle of the blade and {tilt:0.0} degrees beside it\n";
                var step = 1.0 / rate + 0.001;
                bool Soon(double time, double should) => time >= should - 0.001 && time <= should + step;
                var landings = table.Landings().OrderBy(landing => landing.Time).ToArray();
                var expected = table.Cuts().ToArray();
                Require(landings.Length == 9 && expected.Length == 3, "The show has 9 landings and 3 cuts.");
                Require(Math.Abs(before - table.TheShow.length) < 0.05, told + $"One round: {before}");
                Require(landed.Count == landings.Length, told + "Dust at " + string.Join(", ", landed.Select(each => each.Time.ToString("0.000"))));
                for (var index = 0; index < landings.Length; ++index)
                {
                    var (time, place, size, left, right) = landed[index];
                    var (should, landing, _) = landings[index];
                    var (own, other) = landing.foot == "l" ? (left, right) : (right, left);
                    var there = LiberaHumanoidTable.Place(landing.place) + new Vector3(0, 0, table.WayAt(time));
                    Require(Vector3.Distance(place, there) < 0.01f, told + $"Landing {index}: dust at {place}, not at {there}.");
                    Require(Soon(time, should) && own < BesideFoot && own < other && Mathf.Abs(place.y) < 0.002f && Mathf.Abs(size - landing.size) < 0.001f,
                        told + $"Landing {index} ({landing.foot} at {should:0.000} s): dust at {time:0.000} s, {own:0.000} m beside the foot, {other:0.000} m beside the other, height {place.y:0.000}, size {size}");
                }
                Require(cuts.Count == expected.Length, told + $"{expected.Length} cuts.");
                for (var index = 0; index < expected.Length; ++index)
                    Require(Soon(cuts[index][0], expected[index].From) && Soon(cuts[index][1], expected[index].To),
                        told + $"Cut {index} from {expected[index].From:0.00} to {expected[index].To:0.00} s: {cuts[index][0]:0.000} to {cuts[index][1]:0.000} s");
                Require(wrong == 0, told + $"{wrong} frames of a cut without exactly one birth, or with births outside.");
                Require(worst < 0.01f && tilt < 1, told + "The trail lies on the blade.");
                return told;
            }
        }

        sealed class Film
        {
            readonly string folder;
            readonly Camera camera = Camera.main;

            internal Film(string folder)
            {
                this.folder = folder;
                Directory.CreateDirectory(folder);
                if (!camera.targetTexture) camera.targetTexture = new RenderTexture(1280, 720, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB) { antiAliasing = 4 };
            }

            internal void Shoot(int frame)
            {
                var before = RenderTexture.active;
                RenderTexture.active = camera.targetTexture;
                var picture = new Texture2D(1280, 720, TextureFormat.RGB24, false);
                picture.ReadPixels(new Rect(0, 0, 1280, 720), 0, 0);
                RenderTexture.active = before;
                File.WriteAllBytes(Path.Combine(folder, $"a{frame:00000000}.png"), picture.EncodeToPNG());
                UnityEngine.Object.Destroy(picture);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void End(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
#endif
