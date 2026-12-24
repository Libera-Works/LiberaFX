#if LIBERA_UNITY_TIMELINE
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using LiberaFx.Unity.Timeline;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Playables;
using UnityEngine.SceneManagement;
using UnityEngine.Timeline;

namespace LiberaFx.Unity.Editor
{
    /// <summary>What happens in the movements of the samples' figure at which moment: the extras of Humanoid.glb (Tools/HumanoidModel/events.py). That file
    /// is right-handed, so X changes its sign.</summary>
    [Serializable]
    internal sealed class LiberaHumanoidTable
    {
        [Serializable] internal sealed class Landing { public float time; public string foot; public float[] place; public float size; }
        [Serializable] internal sealed class Cut { public float from; public float to; }
        [Serializable] internal sealed class Events { public Cut[] trail; public Landing[] landings; }
        [Serializable] internal sealed class Clip { public string name; public Events extras; }
        [Serializable] internal sealed class Blade { public string bone; public string tip; }
        [Serializable] internal sealed class Shown { public string clip; public float from; public float to; }
        [Serializable] internal sealed class Step { public float time; public float z; }
        [Serializable] internal sealed class Camera { public float[] eye; public float[] at; public float fov; }
        [Serializable] internal sealed class Show { public float length; public Shown[] clips; public Step[] way; public Camera camera; }
        [Serializable] internal sealed class SceneExtras { public Blade blade; public Show show; }
        [Serializable] internal sealed class Scene { public SceneExtras extras; }

        public Clip[] animations;
        public Scene[] scenes;

        internal Blade TheBlade => scenes[0].extras.blade;
        internal Show TheShow => scenes[0].extras.show;

        internal static LiberaHumanoidTable Read(string path)
        {
            var bytes = File.ReadAllBytes(path);
            var text = System.Text.Encoding.UTF8.GetString(bytes, 20, BitConverter.ToInt32(bytes, 12));
            return JsonUtility.FromJson<LiberaHumanoidTable>(text);
        }

        internal static Vector3 Place(float[] at) => new Vector3(-at[0], at[1], at[2]);

        /// <summary>Every landing of the show: when, which one of the table, and in which clip. While the next clip comes in, the feet of the one before still land.</summary>
        internal IEnumerable<(double Time, Landing Landing, string Clip)> Landings()
        {
            const double Walk = 64 / 60.0; // the only clip with landings that goes round
            foreach (var shown in TheShow.clips)
                for (double start = shown.from; start == shown.from || shown.clip == "Walk" && start < shown.to; start += Walk)
                    foreach (var landing in EventsOf(shown).landings ?? Array.Empty<Landing>())
                        if (start + landing.time < shown.to) yield return (start + landing.time, landing, shown.clip);
        }

        /// <summary>How far the figure has come along Z.</summary>
        internal float WayAt(double time)
        {
            var way = TheShow.way;
            var next = Math.Max(Array.FindIndex(way, step => step.time > time), 1);
            return Mathf.Lerp(way[next - 1].z, way[next].z, Mathf.InverseLerp(way[next - 1].time, way[next].time, (float)time));
        }

        /// <summary>Every cut of the show.</summary>
        internal IEnumerable<(double From, double To)> Cuts() =>
            TheShow.clips.SelectMany(shown => (EventsOf(shown).trail ?? Array.Empty<Cut>()).Select(cut => ((double)shown.from + cut.from, (double)shown.from + cut.to)));

        Events EventsOf(Shown shown) => animations.Single(clip => clip.name == shown.clip).extras ?? new Events();
    }

    /// <summary>
    /// Writes Unity's sample for effects in animations (#287): the scene and its Timeline, from the figure (Humanoid.fbx), the two effects and the
    /// table in Humanoid.glb. Not part of the package. Tools/Write-AnimationSamples.py --engine unity puts the files into
    /// Assets/EffectsInAnimations, runs LiberaFx.Unity.Editor.LiberaAnimationSampleWriter.Write and copies the folder back.
    /// </summary>
    public static class LiberaAnimationSampleWriter
    {
        internal const string Folder = "Assets/EffectsInAnimations/";
        internal const string SceneName = "EffectsInAnimations";

        public static void Write()
        {
            try
            {
                var table = LiberaHumanoidTable.Read(Environment.GetEnvironmentVariable("LIBERAFX_HUMANOID"));
                ImportFigure();
                Make(table);
                EditorApplication.Exit(0);
            }
            catch (Exception error)
            {
                Debug.LogException(error);
                EditorApplication.Exit(1);
            }
        }

        static void ImportFigure()
        {
            foreach (var file in new[] { "Humanoid.fbx", "Ground.fbx" })
            {
                var importer = (ModelImporter)AssetImporter.GetAtPath(Folder + file);
                importer.bakeAxisConversion = false; // with it the figure would look back, along -Z
                importer.animationType = file == "Humanoid.fbx" ? ModelImporterAnimationType.Generic : ModelImporterAnimationType.None;
                importer.importCameras = importer.importLights = false;
                if (file == "Humanoid.fbx")
                {
                    importer.resampleCurves = true;
                    importer.animationCompression = ModelImporterAnimationCompression.Off; // the blade is fast
                    var clips = importer.defaultClipAnimations;
                    foreach (var clip in clips)
                    {
                        clip.name = clip.takeName.Split('|').Last();
                        clip.loopTime = clip.name == "Walk" || clip.name == "Idle";
                    }
                    importer.clipAnimations = clips;
                }
                importer.SaveAndReimport();
            }
        }

        static void Make(LiberaHumanoidTable table)
        {
            var show = table.TheShow;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var director = new GameObject("Show").AddComponent<PlayableDirector>();
            var mover = director.gameObject.AddComponent<Animator>(); // it moves a child: Timeline takes a clip on the animator's own object for root motion
            var figure = new GameObject("Figure");
            figure.transform.SetParent(director.transform, false);
            var humanoid = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(Folder + "Humanoid.fbx"));
            humanoid.transform.SetParent(figure.transform, false);
            var body = humanoid.TryGetComponent<Animator>(out var own) ? own : humanoid.AddComponent<Animator>();
            body.applyRootMotion = false;
            body.cullingMode = AnimatorCullingMode.AlwaysAnimate;

            var timeline = ScriptableObject.CreateInstance<TimelineAsset>();
            AssetDatabase.CreateAsset(timeline, Folder + SceneName + ".playable");
            timeline.editorSettings.frameRate = 60;
            timeline.durationMode = TimelineAsset.DurationMode.FixedLength;
            timeline.fixedDuration = show.length;
            director.playableAsset = timeline;
            director.extrapolationMode = DirectorWrapMode.Loop;

            var movements = AssetDatabase.LoadAllAssetsAtPath(Folder + "Humanoid.fbx").OfType<AnimationClip>().Where(clip => !clip.name.StartsWith("__")).ToDictionary(clip => clip.name);
            var clips = timeline.CreateTrack<AnimationTrack>(null, "Figure");
            clips.trackOffset = TrackOffset.ApplySceneOffsets;
            director.SetGenericBinding(clips, body);
            foreach (var shown in show.clips)
            {
                var clip = clips.CreateClip(movements[shown.clip]);
                clip.displayName = shown.clip;
                clip.start = shown.from;
                clip.duration = shown.to - shown.from; // where two clips overlap, Timeline goes over from one to the other
                ((AnimationPlayableAsset)clip.asset).removeStartOffset = false;
            }

            var way = new AnimationClip { name = "Way of the figure", frameRate = 60 };
            var keys = new AnimationCurve(show.way.Select(step => new Keyframe(step.time, step.z)).ToArray());
            for (var index = 0; index < keys.length; ++index)
            {
                AnimationUtility.SetKeyLeftTangentMode(keys, index, AnimationUtility.TangentMode.Linear);
                AnimationUtility.SetKeyRightTangentMode(keys, index, AnimationUtility.TangentMode.Linear);
            }
            foreach (var axis in "xyz")
                AnimationUtility.SetEditorCurve(way, EditorCurveBinding.FloatCurve("Figure", typeof(Transform), "m_LocalPosition." + axis), axis == 'z' ? keys : AnimationCurve.Constant(0, show.length, 0));
            AssetDatabase.AddObjectToAsset(way, timeline);
            var moving = timeline.CreateTrack<AnimationTrack>(null, "Way");
            moving.trackOffset = TrackOffset.ApplySceneOffsets;
            director.SetGenericBinding(moving, mover);
            var gone = moving.CreateClip(way);
            gone.start = 0;
            gone.duration = show.length;
            ((AnimationPlayableAsset)gone.asset).removeStartOffset = false;

            // The blade: the effect stands half its length (0.45 m) below the tip, and its Z axis points along the blade.
            var bones = humanoid.GetComponentsInChildren<Transform>();
            var hand = bones.Single(bone => bone.name == table.TheBlade.bone);
            var tip = hand.InverseTransformPoint(bones.Single(bone => bone.name == table.TheBlade.tip).position);
            var trail = Effect("Trail", "SwordTrail.lfxp", hand);
            trail.transform.localPosition = tip - tip.normalized * 0.45f;
            trail.transform.localRotation = Quaternion.LookRotation(tip.normalized);
            var trailTrack = timeline.CreateTrack<LiberaFxEffectTrack>(null, "Trail of the blade");
            director.SetGenericBinding(trailTrack, trail);
            foreach (var (from, to) in table.Cuts()) Put(trailTrack, "Cut", from, to - from);

            // An effect for each place in the space of the figure where a foot comes down.
            foreach (var place in table.Landings().GroupBy(landing => landing.Landing))
            {
                var name = $"Dust {place.First().Clip} {(place.Key.foot == "l" ? "left" : "right")}";
                var dust = Effect(name, "FootstepDust.lfxp", figure.transform);
                dust.transform.localPosition = LiberaHumanoidTable.Place(place.Key.place);
                dust.transform.localScale = Vector3.one * place.Key.size;
                var track = timeline.CreateTrack<LiberaFxEffectTrack>(null, name);
                director.SetGenericBinding(track, dust);
                foreach (var landing in place) Put(track, "Landing", landing.Time, 0.2);
            }

            Surroundings(show.camera);
            EditorUtility.SetDirty(timeline);
            AssetDatabase.SaveAssets();
            if (!EditorSceneManager.SaveScene(scene, Folder + SceneName + ".unity")) throw new IOException("The scene was not saved.");
        }

        static LiberaFxEffect Effect(string name, string package, Transform parent)
        {
            var owner = new GameObject(name);
            owner.transform.SetParent(parent, false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            var values = new SerializedObject(effect);
            values.FindProperty("package").objectReferenceValue = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(Folder + package)
                ?? throw new FileNotFoundException(package);
            values.FindProperty("playOnEnable").boolValue = false; // the Timeline plays it
            values.ApplyModifiedPropertiesWithoutUndo();
            return effect;
        }

        static void Put(LiberaFxEffectTrack track, string name, double from, double length)
        {
            var clip = track.CreateClip<LiberaFxEffectClip>();
            clip.displayName = name;
            clip.start = from;
            clip.duration = length;
        }

        static void Surroundings(LiberaHumanoidTable.Camera view)
        {
            // From a model file: its material fits the render pipeline of the project.
            var ground = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(Folder + "Ground.fbx"));
            ground.name = "Ground";
            var camera = new GameObject("Camera").AddComponent<Camera>();
            camera.tag = "MainCamera";
            camera.fieldOfView = view.fov;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.012f, 0.014f, 0.018f).gamma;
            camera.transform.position = LiberaHumanoidTable.Place(view.eye);
            camera.transform.LookAt(LiberaHumanoidTable.Place(view.at));
            RenderSettings.skybox = null;
            RenderSettings.reflectionIntensity = 0; // the ground stays dark, so that the dust shows
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = (new Color(0.5f, 0.55f, 0.65f) * 0.25f).gamma;
            Light("Sun", new Vector3(1, -1.6f, -0.7f), 1.1f, LightShadows.Soft);
            Light("Fill", new Vector3(0.3f, -0.5f, 1), 0.3f, LightShadows.None); // the side that the first one leaves black
        }

        static void Light(string name, Vector3 along, float intensity, LightShadows shadows)
        {
            var lamp = new GameObject(name).AddComponent<Light>();
            lamp.type = LightType.Directional;
            lamp.intensity = intensity;
            lamp.shadows = shadows;
            lamp.transform.rotation = Quaternion.LookRotation(along);
        }
    }
}
#endif
