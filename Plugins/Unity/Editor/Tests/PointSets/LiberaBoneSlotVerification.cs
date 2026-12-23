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
    /// moves, and the list changes while it plays. At the end the rotation and the velocity of a bone and of a Transform on it,
    /// with the numbers that Unreal and Godot have too. Then an Animator moves the character, and every frame is
    /// compared with the bones themselves.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaBoneSlotVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaBoneSlotVerification
    {
        const string Key = "LiberaBoneSlotVerification.Active", Slot = "Bullets";
        static readonly List<string> warnings = new List<string>();
        static Transform one, two;
        static LiberaFxEffect first, second, own, relative, absolute;
        static byte[] systemId, turnSystemId;
        static int startFrame, step, movedFrame;
        static Transform three;
        static bool moving;
        // The pose after the frame before, for the character that an Animator moves.
        static readonly string[] AnimatedPoints = { "root/hand_l", "root/hand_l/blade" };
        static readonly Vector3[] placesBefore = new Vector3[2];
        static Quaternion restHand, handBefore;
        static float fastest, sharpest;
        static int frameBefore, animatedFrames;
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
                turnSystemId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "bone-turn.system.txt")).Trim()).Id;
                three = Character("Three", new Vector3(0, 1, -5), 60, true);
                restHand = Quaternion.Inverse(three.rotation) * three.Find("root/hand_l").rotation;
                relative = Effect(File.ReadAllBytes(Path.Combine(directory, "bone-turn.lfxp")), three, "hand_l, blade");
                absolute = Effect(File.ReadAllBytes(Path.Combine(directory, "bone-axes.lfxp")), three, "hand_l, blade");
                Time.captureFramerate = 60; // every frame is a sixtieth of a second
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
        static Transform Character(string name, Vector3 place, float turn, bool bound = false)
        {
            var character = new GameObject(name).transform;
            character.SetPositionAndRotation(place, Quaternion.Euler(0, turn, 0));
            var bones = new List<Transform> { Bone("root", character, Vector3.zero) };
            bones.Add(Bone("hand_l", bones[0], new Vector3(-.5f, 1, .05f)));
            bones.Add(Bone("hand_r", bones[0], new Vector3(.5f, 1, .05f)));
            bones.Add(Bone("foot_r", bones[0], new Vector3(.2f, .01f, 0)));
            bones.Add(Bone("foot_l", bones[0], new Vector3(-.2f, .01f, 0)));
            if (bound)
            {
                // The rest pose has a turn of its own, and the blade is turned on the hand.
                bones[1].localRotation = Quaternion.Euler(30, 40, 50);
                Bone("blade", bones[1], new Vector3(0, .3f, 0)).localRotation = Quaternion.Euler(10, 20, 30);
            }
            foreach (var part in new[] { "Body", "Hat" })
            {
                var renderer = Bone(part, character, Vector3.zero).gameObject.AddComponent<SkinnedMeshRenderer>();
                if (bound)
                {
                    renderer.transform.localRotation = Quaternion.Euler(-90, 0, 0); // as importers do; the bind poses have it in them
                    var mesh = new Mesh { vertices = new Vector3[3], triangles = new[] { 0, 1, 2 } };
                    mesh.boneWeights = new BoneWeight[3];
                    mesh.bindposes = bones.ConvertAll(bone => bone.worldToLocalMatrix * renderer.transform.localToWorldMatrix).ToArray();
                    renderer.sharedMesh = mesh;
                }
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
            CheckStep();
            // Once a frame, so that the character has one speed.
            if (!moving || movedFrame == Time.frameCount) return;
            movedFrame = Time.frameCount;
            three.position += new Vector3(.6f, 0, 0);
        }

        static void CheckStep()
        {
            try
            {
                Require(Time.frameCount < startFrame + 600, "No particle was born: " + first.LastError + second.LastError);
                if (first.InspectCpuParticleCount(systemId, out var count) != NativeResult.Ok || count == 0 ||
                    second.InspectCpuParticleCount(systemId, out count) != NativeResult.Ok || count == 0 ||
                    own.InspectCpuParticleCount(systemId, out count) != NativeResult.Ok || count == 0 ||
                    relative.InspectCpuParticleCount(turnSystemId, out count) != NativeResult.Ok || count == 0 ||
                    absolute.InspectCpuParticleCount(turnSystemId, out count) != NativeResult.Ok || count == 0) return;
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
                        Turned(new Vector3(.25f, .5f, 1), Vector3.zero, "Rest pose");
                        // Forward goes to the right.
                        var hand = three.Find("root/hand_l");
                        hand.rotation = Quaternion.AngleAxis(90, Vector3.up) * hand.rotation;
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
                        // The bone turned two steps ago, so it has no velocity any more.
                        Turned(new Vector3(1, .5f, -.25f), Vector3.zero, "Turned");
                        moving = true;
                        break;
                    case 3:
                        // 0.6 m in a sixtieth of a second: 36 metres a second, of which a tenth is seen.
                        if (Time.frameCount < startFrame + 6) return;
                        Turned(new Vector3(1, .5f, -.25f), three.InverseTransformDirection(new Vector3(3.6f, 0, 0)), "Moving");
                        Animate();
                        break;
                    case 4:
                        if (!Animated()) return;
                        moving = false;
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

        // The particles of these two are at the point, and then at the offset (right 0.25, up 0.5, forward 1) turned with the
        // point, and a tenth of its velocity. Relative: the turn of the bone since its rest pose, for a Transform on it too.
        // Absolute: the own axes of the bone or Transform.
        static void Turned(Vector3 turned, Vector3 moved, string what)
        {
            foreach (var path in new[] { "root/hand_l", "root/hand_l/blade" })
            {
                var bone = three.Find(path);
                var point = path.EndsWith("blade") ? 1 : 0;
                var axes = absolute.transform.InverseTransformDirection(bone.TransformDirection(new Vector3(.25f, .5f, 1)));
                Follows(relative, point, bone, "Relative, " + what, turned + moved, turnSystemId);
                Follows(absolute, point, bone, "Absolute, " + what, axes + moved, turnSystemId);
            }
        }

        // The root sways, and the hand on it goes up and down and turns; the character moves on as before.
        static void Animate()
        {
            var clip = new AnimationClip { name = "wave" };
            void Curve(string path, string property, params float[] values)
            {
                var keys = new Keyframe[values.Length];
                for (var index = 0; index < keys.Length; ++index) keys[index] = new Keyframe(index * .25f, values[index]);
                clip.SetCurve(path, typeof(Transform), property, new AnimationCurve(keys));
            }
            void Turns(string path, params Quaternion[] turns)
            {
                Curve(path, "localRotation.x", Array.ConvertAll(turns, turn => turn.x));
                Curve(path, "localRotation.y", Array.ConvertAll(turns, turn => turn.y));
                Curve(path, "localRotation.z", Array.ConvertAll(turns, turn => turn.z));
                Curve(path, "localRotation.w", Array.ConvertAll(turns, turn => turn.w));
            }
            Turns("root", Quaternion.identity, Quaternion.Euler(0, 40, 10), Quaternion.Euler(0, 70, -10), Quaternion.Euler(0, 30, 0),
                Quaternion.identity, Quaternion.Euler(0, 40, 10), Quaternion.Euler(0, 70, -10), Quaternion.Euler(0, 30, 0), Quaternion.identity);
            Turns("root/hand_l", Quaternion.identity, Quaternion.Euler(50, 0, 0), Quaternion.Euler(80, 30, 0), Quaternion.Euler(20, 60, 0),
                Quaternion.identity, Quaternion.Euler(50, 0, 0), Quaternion.Euler(80, 30, 0), Quaternion.Euler(20, 60, 0), Quaternion.identity);
            Curve("root/hand_l", "localPosition.x", -.5f, -.6f, -.5f, -.4f, -.5f, -.6f, -.5f, -.4f, -.5f);
            Curve("root/hand_l", "localPosition.y", 1, 1.4f, 1, .7f, 1, 1.4f, 1, .7f, 1);
            Curve("root/hand_l", "localPosition.z", .05f, .05f, .3f, .05f, .05f, .05f, .3f, .05f, .05f);
            var animator = three.gameObject.AddComponent<Animator>();
            animator.applyRootMotion = false;
            animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
            UnityEngine.Playables.AnimationPlayableUtilities.PlayClip(animator, clip, out _);
            frameBefore = animatedFrames = 0;
            fastest = sharpest = 0;
        }

        // After every frame: position, rotation and velocity of the particles against the bone and the Transform on it, in the pose
        // of that very frame. True after 60 frames.
        static bool Animated()
        {
            var frame = Time.frameCount;
            if (frame == frameBefore) return false; // an update of the Editor without a frame of the game
            var hand = three.Find(AnimatedPoints[0]);
            var consecutive = frame == frameBefore + 1;
            if (consecutive && frame > startFrame + 4)
            {
                // The turn of the hand since the bind pose, which the blade on it has too.
                var toWorld = three.rotation;
                var since = toWorld * (Quaternion.Inverse(toWorld) * hand.rotation) * Quaternion.Inverse(restHand) * Quaternion.Inverse(toWorld);
                var offset = new Vector3(.25f, .5f, 1);
                for (var point = 0; point < AnimatedPoints.Length; ++point)
                {
                    var bone = three.Find(AnimatedPoints[point]);
                    var velocity = (bone.position - placesBefore[point]) * 60;
                    var moved = relative.transform.InverseTransformDirection(velocity) * .1f;
                    var turned = relative.transform.InverseTransformDirection(since * relative.transform.TransformDirection(offset));
                    var axes = absolute.transform.InverseTransformDirection(bone.rotation * offset);
                    Follows(relative, point, bone, "Relative, animated, frame " + animatedFrames, turned + moved, turnSystemId);
                    Follows(absolute, point, bone, "Absolute, animated, frame " + animatedFrames, axes + moved, turnSystemId);
                    // Without the way of the character, 36 metres a second to the side.
                    fastest = Mathf.Max(fastest, (velocity - new Vector3(36, 0, 0)).magnitude);
                }
                sharpest = Mathf.Max(sharpest, Quaternion.Angle(handBefore, hand.rotation));
                ++animatedFrames;
            }
            for (var point = 0; point < AnimatedPoints.Length; ++point) placesBefore[point] = three.Find(AnimatedPoints[point]).position;
            handBefore = hand.rotation;
            frameBefore = frame;
            if (animatedFrames < 60) return false;
            Require(fastest > 1 && sharpest > 2, $"The Animator moves the hand: {fastest} m/s, {sharpest} degrees a frame");
            return true;
        }

        // Particle point + 1 is at the bone, in the effect's space. Without a bone nothing is drawn for that point.
        static void Follows(LiberaFxEffect effect, int point, Transform bone, string what, Vector3 added = default, byte[] system = null)
        {
            system ??= systemId;
            for (var index = 0u; index < 16; ++index)
            {
                Require(effect.InspectCpuParticle(system, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                if (particle.Id != (ulong)point + 1) continue;
                if (bone == null)
                {
                    Require(particle.SizeX == 0, $"{what}: nothing is drawn for point {point}");
                    return;
                }
                var expected = effect.transform.InverseTransformPoint(bone.position) + added;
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
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
