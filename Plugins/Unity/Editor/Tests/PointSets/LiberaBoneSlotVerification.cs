using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #165 bones and sockets as points (docs/design/bones.md), as Unreal's Libera.Runtime.BoneSlot and Godot's
    /// bone_slot_smoke: the BulletHell sample, whose particle n follows point n of the slot "Bullets", on two characters.
    /// One has the hands, the other a foot, a name that is missing, and the other foot; only the list differs. Then a bone
    /// moves, and the list changes while it plays.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaBoneSlotVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaBoneSlotVerification
    {
        const string Key = "LiberaBoneSlotVerification.Active", Slot = "Bullets";
        static readonly List<string> warnings = new List<string>();
        static Transform one, two;
        static LiberaFxEffect first, second, own;
        static byte[] systemId;
        static int startFrame, step;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "bone-slot-verification.txt");

        static LiberaBoneSlotVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "bone-slot.lfxp"));
                systemId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "bone-slot.system.txt")).Trim()).Id;
                Application.logMessageReceived += Logged;
                var camera = new GameObject("Bone slot camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                one = Character("One", new Vector3(1, 2, 3), 90);
                two = Character("Two", new Vector3(-4, 0, .5f), -30);
                first = Effect(bytes, one, "hand_l, Hand_R");
                first.SetBoneSlot("Bulets", "hand_l"); // the effect has no such slot: said once, with the names it has
                second = Effect(bytes, two.Find("root"), "foot_l, tail, foot_r");
                // This one brings its own list, and the component says nothing.
                own = Effect(File.ReadAllBytes(Path.Combine(directory, "bone-list.lfxp")), two.Find("root"), null);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Logged(string message, string stack, LogType type)
        {
            if (type == LogType.Warning) warnings.Add(message);
        }

        // Two skinned parts on one skeleton: they are one character.
        static Transform Character(string name, Vector3 place, float turn)
        {
            var character = new GameObject(name).transform;
            character.SetPositionAndRotation(place, Quaternion.Euler(0, turn, 0));
            var bones = new List<Transform> { Bone("root", character, Vector3.zero) };
            bones.Add(Bone("hand_l", bones[0], new Vector3(-.5f, 1, .05f)));
            bones.Add(Bone("hand_r", bones[0], new Vector3(.5f, 1, .05f)));
            bones.Add(Bone("foot_r", bones[0], new Vector3(.2f, .01f, 0)));
            bones.Add(Bone("foot_l", bones[0], new Vector3(-.2f, .01f, 0)));
            foreach (var part in new[] { "Body", "Hat" })
            {
                var renderer = Bone(part, character, Vector3.zero).gameObject.AddComponent<SkinnedMeshRenderer>();
                renderer.bones = bones.ToArray();
                renderer.rootBone = bones[0];
            }
            return character;
        }

        static Transform Bone(string name, Transform parent, Vector3 place)
        {
            var bone = new GameObject(name).transform;
            bone.SetParent(parent, false);
            bone.localPosition = place;
            return bone;
        }

        static LiberaFxEffect Effect(byte[] bytes, Transform parent, string bones)
        {
            var owner = new GameObject("Effect on " + parent.name);
            owner.SetActive(false);
            owner.transform.SetParent(parent, false);
            owner.transform.localPosition = new Vector3(.1f, .2f, .3f);
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var effect = owner.AddComponent<LiberaFxEffect>();
            if (bones != null) effect.SetBoneSlot(Slot, bones);
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            return effect;
        }

        // A change made here is before the next frame: the check after that frame sees the pose of that very frame.
        static void Check()
        {
            try
            {
                Require(Time.frameCount < startFrame + 600, "No particle was born: " + first.LastError + second.LastError);
                if (first.InspectCpuParticleCount(systemId, out var count) != NativeResult.Ok || count == 0 ||
                    second.InspectCpuParticleCount(systemId, out count) != NativeResult.Ok || count == 0 ||
                    own.InspectCpuParticleCount(systemId, out count) != NativeResult.Ok || count == 0) return;
                if (Time.frameCount <= startFrame + 1) return;
                switch (step)
                {
                    case 0:
                        Follows(first, 0, one.Find("root/hand_l"), "Hands");
                        Follows(first, 1, one.Find("root/hand_r"), "Hands");
                        Follows(first, 2, null, "Hands");
                        Follows(second, 0, two.Find("root/foot_l"), "Feet");
                        Follows(second, 2, two.Find("root/foot_r"), "Feet");
                        Follows(second, 3, null, "Feet");
                        Follows(own, 0, two.Find("root/hand_l"), "Own list");
                        Follows(own, 3, two.Find("root/foot_r"), "Own list");
                        Follows(own, 4, null, "Own list");
                        own.SetBoneSlot(Slot, "foot_r");
                        one.Find("root/hand_l").localPosition = new Vector3(-.3f, 2, .4f);
                        break;
                    case 1:
                        Follows(first, 0, one.Find("root/hand_l"), "Raised");
                        Follows(own, 0, two.Find("root/foot_r"), "List of the component");
                        Follows(own, 1, null, "List of the component");
                        Bone("sword", one.Find("root/hand_r"), new Vector3(0, .8f, 0));
                        first.SetBoneSlot(Slot, "foot_*, sword");
                        break;
                    case 2:
                        Follows(first, 0, one.Find("root/foot_l"), "Changed");
                        Follows(first, 1, one.Find("root/foot_r"), "Changed");
                        Follows(first, 2, one.Find("root/hand_r/sword"), "Changed");
                        startFrame = Time.frameCount;
                        break;
                    default:
                        // The missing name is looked for again and again, and said once.
                        if (Time.frameCount < startFrame + 40) return;
                        var said = warnings.FindAll(text => text.Contains("'tail' was not found"));
                        Require(said.Count == 1 && said[0].Contains("bone slot '" + Slot + "' on Two"), "One warning for the missing name: " +
                            string.Join(" | ", warnings));
                        Require(warnings.FindAll(text => text.Contains("no External Points slot 'Bulets'. It has: Bullets.")).Count == 1,
                            "One warning for the wrong slot: " + string.Join(" | ", warnings));
                        EditorApplication.update -= Check;
                        File.WriteAllText(ResultPath, said[0] + "\nPASS: Unity bone slots match Unreal\n");
                        Finish(null);
                        return;
                }
                ++step;
                startFrame = Time.frameCount;
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        // Particle point + 1 is at the bone, in the effect's space. Without a bone nothing is drawn for that point.
        static void Follows(LiberaFxEffect effect, int point, Transform bone, string what)
        {
            for (var index = 0u; index < 16; ++index)
            {
                Require(effect.InspectCpuParticle(systemId, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                if (particle.Id != (ulong)point + 1) continue;
                if (bone == null)
                {
                    Require(particle.SizeX == 0, $"{what}: nothing is drawn for point {point}");
                    return;
                }
                var expected = effect.transform.InverseTransformPoint(bone.position);
                var got = new Vector3(particle.PositionX, particle.PositionY, particle.PositionZ);
                Require(particle.SizeX > 0 && (got - expected).magnitude < .001f,
                    $"{what}: point {point} is at {bone.name}: {expected:F4}, not {got:F4}");
                return;
            }
            Require(false, $"{what}: no particle for point {point}");
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Application.logMessageReceived -= Logged;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
