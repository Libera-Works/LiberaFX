using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #165 bones and sockets as points of this effect (docs/design/bones.md). Core has the rules of the list; this file finds
    // the skeleton, hands over the names of its Transforms, and gives those of the chosen ones in this object's space before
    // every step (after the Animator: the effects step at the end of LateUpdate).
    public sealed partial class LiberaFxEffect
    {
        [Serializable]
        public sealed class BoneSlot
        {
            [Tooltip("The slot that External Points names in the effect.")]
            public string slot = "Bones";
            [Tooltip("Names of bones and sockets with commas, for example \"hand_l, hand_r\". Point 0 is the first one. " +
                "\"finger_*\" takes every name that fits, sorted by name. \";\" starts a new group: a line joins the points of one group. Empty: the list that the effect brings.")]
            public string bones = "";
            [Tooltip("A Skinned Mesh Renderer, or the Transform above the bones. Empty: the character this effect is placed on.")]
            public Component skeleton;
        }

        [SerializeField] private List<BoneSlot> boneSlots = new List<BoneSlot>();
        // The bones that fill the effect's External Points slots. The same effect joins the hands of one character and the
        // feet of another; only this list differs.
        public List<BoneSlot> BoneSlots => boneSlots;

        // Fills a slot with other bones, also while the effect plays. An empty list: the one the effect brings, else no points.
        public void SetBoneSlot(string slot, string bones, Component skeleton = null)
        {
            if (string.IsNullOrEmpty(slot)) throw new ArgumentException("A bone slot needs a name.", nameof(slot));
            var entry = boneSlots.Find(item => item != null && item.slot == slot);
            if (entry == null) boneSlots.Add(entry = new BoneSlot { slot = slot });
            entry.bones = bones ?? "";
            entry.skeleton = skeleton;
        }

        // A name or skeleton that is missing may come later (a weapon in the hand): it is looked for again after so many steps.
        private const int BoneSlotLookAgain = LiberaNative.LIBERA_BONE_SLOT_LOOK_AGAIN_FRAMES;
        private const uint MissingBone = uint.MaxValue;

        private sealed class BoneSlotState
        {
            public string bones, saidNoSkeleton = "";
            public Component named;
            public Transform root, parent;
            public Transform[] points = Array.Empty<Transform>(); // null where the bone is missing
            public bool[] present = Array.Empty<bool>();
            public float[] matrices = Array.Empty<float>();
            // Null unless the effect reads how far the bones have turned: the bone each point hangs on, and its rest pose in
            // the space of restIn (the renderer that has the bone).
            public Transform[] restBones, restIn;
            public Matrix4x4[] rest;
            public float[] boneMatrices, restMatrices;
            public int lookAgain;
            public ulong name; // the slot as a shared name (#593)
        }
        private readonly Dictionary<string, BoneSlotState> boneSlotStates = new Dictionary<string, BoneSlotState>();

        // The lists the effect brings, by slot. They count where this component has no list.
        private readonly List<BoneSlot> packageBoneSlots = new List<BoneSlot>();

        private static BoneSlot BoneSlotOf(List<BoneSlot> slots, string slot)
        {
            foreach (var entry in slots)
                if (entry != null && entry.slot == slot) return entry;
            return null;
        }

        private string BonesOf(BoneSlot entry) =>
            string.IsNullOrEmpty(entry.bones) ? BoneSlotOf(packageBoneSlots, entry.slot)?.bones ?? "" : entry.bones;

        private NativeResult PublishBoneSlots(NativeInstance.NativeSpawnableHostBase current)
        {
            if (boneSlots.Count == 0 && boneSlotStates.Count == 0 && packageBoneSlots.Count == 0) return NativeResult.Ok;
            // A slot that left the component is empty from now on.
            List<string> gone = null;
            foreach (var known in boneSlotStates.Keys)
                if (!HasBoneSlot(known)) (gone ??= new List<string>()).Add(known);
            if (gone != null)
                foreach (var slot in gone)
                {
                    var emptied = current.SetPointSetBones(slot, "", Array.Empty<string>(), out _, out _);
                    if (emptied != NativeResult.Ok) return emptied;
                    boneSlotStates.Remove(slot);
                }
            var toLocal = transform.worldToLocalMatrix;
            for (var index = 0; index < boneSlots.Count + packageBoneSlots.Count; ++index)
            {
                var own = index < boneSlots.Count;
                var entry = own ? boneSlots[index] : packageBoneSlots[index - boneSlots.Count];
                if (entry == null || string.IsNullOrEmpty(entry.slot)) continue;
                if (!own && (string.IsNullOrEmpty(entry.bones) || BoneSlotOf(boneSlots, entry.slot) != null)) continue;
                if (!boneSlotStates.TryGetValue(entry.slot, out var state))
                    boneSlotStates[entry.slot] = state = new BoneSlotState { name = LiberaFxSharedNameList.Number(entry.slot) };
                if (!BoneSlotIsCurrent(entry, state))
                {
                    var found = FindBoneSlot(current, entry, state);
                    if (found != NativeResult.Ok) return found;
                }
                if (state.points.Length == 0) continue;
                for (var point = 0; point < state.points.Length; ++point)
                {
                    if (!state.present[point]) continue;
                    PutBoneSlotMatrix(toLocal * state.points[point].localToWorldMatrix, state.matrices, point);
                    if (state.rest == null) continue;
                    PutBoneSlotMatrix(toLocal * state.restBones[point].localToWorldMatrix, state.boneMatrices, point);
                    PutBoneSlotMatrix(toLocal * state.restIn[point].localToWorldMatrix * state.rest[point], state.restMatrices, point);
                }
                var result = current.SetPointSetBonePose(state.name, state.matrices, state.boneMatrices, state.restMatrices);
                if (result != NativeResult.Ok) return result;
            }
            return NativeResult.Ok;
        }

        private static void PutBoneSlotMatrix(Matrix4x4 matrix, float[] into, int point)
        {
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) into[point * 12 + row * 4 + column] = matrix[row, column];
        }

        // Every step: no lambda, which would make garbage.
        private bool HasBoneSlot(string slot) =>
            BoneSlotOf(boneSlots, slot) != null || !string.IsNullOrEmpty(BoneSlotOf(packageBoneSlots, slot)?.bones);

        private bool BoneSlotIsCurrent(BoneSlot entry, BoneSlotState state)
        {
            if (state.bones != BonesOf(entry) || state.named != entry.skeleton || state.parent != transform.parent) return false;
            if (state.lookAgain > 0 && --state.lookAgain == 0) return false;
            for (var point = 0; point < state.points.Length; ++point)
                if (state.present[point] && (state.points[point] == null ||
                    state.rest != null && (state.restBones[point] == null || state.restIn[point] == null))) return false; // destroyed
            return true;
        }

        private NativeResult FindBoneSlot(NativeInstance.NativeSpawnableHostBase current, BoneSlot entry, BoneSlotState state)
        {
            var why = "";
            var root = entry.skeleton != null ? BoneRoot(entry.skeleton) : FindBoneRoot(out why);
            var transforms = new List<Transform>();
            var names = new List<string>();
            if (root != null)
                foreach (var bone in root.GetComponentsInChildren<Transform>(true))
                {
                    if (bone.IsChildOf(transform)) continue; // this effect and what hangs on it
                    transforms.Add(bone);
                    names.Add(bone.name);
                }
            // Without a skeleton the slot is empty: its names are not missing, nobody looked for them.
            var result = current.SetPointSetBones(entry.slot, root != null ? BonesOf(entry) : "", names, out var bones, out var message);
            if (result != NativeResult.Ok) return result;
            state.bones = BonesOf(entry);
            state.named = entry.skeleton;
            state.root = root;
            state.parent = transform.parent;
            state.points = new Transform[bones.Length];
            state.present = new bool[bones.Length];
            state.matrices = new float[bones.Length * 12];
            state.lookAgain = root != null ? 0 : BoneSlotLookAgain;
            for (var point = 0; point < bones.Length; ++point)
            {
                state.present[point] = bones[point] != MissingBone;
                if (state.present[point]) state.points[point] = transforms[(int)bones[point]];
                else state.lookAgain = BoneSlotLookAgain;
            }
            result = current.PointSetBoneTurns(state.name, out var turns);
            if (result != NativeResult.Ok) return result;
            FindBoneSlotRest(state, turns);
            if (message.Length > 0)
            {
                var animator = root != null ? root.GetComponentInChildren<Animator>(true) : null;
                Debug.LogWarning($"LIBERA FX: {name}: bone slot '{entry.slot}'{(root != null ? " on " + root.name : "")}: {message}" + (animator != null && !animator.hasTransformHierarchy
                    ? " The model is imported with Optimize Game Objects: only its exposed Transforms can be found." : ""), this);
            }
            if (why.Length > 0 && why != state.saidNoSkeleton)
                Debug.LogWarning($"LIBERA FX: {name}: bone slot '{entry.slot}' has no points: {why}", this);
            state.saidNoSkeleton = why;
            return NativeResult.Ok;
        }

        // The rest pose of a bone is the bind pose of a renderer that has it. A Transform that is no bone turns with the nearest
        // bone above it; without one, its rest is where it was found.
        private static void FindBoneSlotRest(BoneSlotState state, bool wanted)
        {
            state.restBones = state.restIn = null;
            state.rest = null;
            state.boneMatrices = state.restMatrices = null;
            if (!wanted) return;
            var count = state.points.Length;
            state.restBones = new Transform[count];
            state.restIn = new Transform[count];
            state.rest = new Matrix4x4[count];
            state.boneMatrices = new float[count * 12];
            state.restMatrices = new float[count * 12];
            if (state.root == null) return;
            var known = new Dictionary<Transform, (Transform renderer, Matrix4x4 rest)>();
            foreach (var renderer in state.root.GetComponentsInChildren<SkinnedMeshRenderer>(true))
            {
                if (renderer.sharedMesh == null) continue;
                var bones = renderer.bones;
                var bindposes = renderer.sharedMesh.bindposes;
                for (var bone = 0; bone < bones.Length && bone < bindposes.Length; ++bone)
                    if (bones[bone] != null && !known.ContainsKey(bones[bone])) known.Add(bones[bone], (renderer.transform, bindposes[bone].inverse));
            }
            for (var point = 0; point < count; ++point)
            {
                if (!state.present[point]) continue;
                var at = state.points[point];
                while (at != null && !known.ContainsKey(at)) at = at == state.root ? null : at.parent;
                state.restBones[point] = at != null ? at : state.points[point];
                state.restIn[point] = at != null ? known[at].renderer : state.root;
                state.rest[point] = at != null ? known[at].rest : state.root.worldToLocalMatrix * state.points[point].localToWorldMatrix;
            }
        }

        // The Transform with all bones below it: for a Skinned Mesh Renderer the nearest one above both it and its bones.
        private static Transform BoneRoot(Component skeleton)
        {
            var renderer = skeleton as SkinnedMeshRenderer;
            if (renderer == null) renderer = skeleton.GetComponent<SkinnedMeshRenderer>();
            if (renderer == null) return skeleton.transform;
            var bone = renderer.rootBone;
            foreach (var item in renderer.bones)
            {
                if (bone != null) break;
                bone = item;
            }
            var root = renderer.transform;
            while (bone != null && root.parent != null && !bone.IsChildOf(root)) root = root.parent;
            return root;
        }

        // The character this effect is placed on: the nearest object above it with Skinned Mesh Renderers below. The parts
        // of one character share a root; two characters below one object are not told apart.
        private Transform FindBoneRoot(out string why)
        {
            why = "";
            for (var at = transform; at != null; at = at.parent)
            {
                var renderers = at.GetComponentsInChildren<SkinnedMeshRenderer>(true);
                if (renderers.Length == 0) continue;
                var roots = new List<Transform>();
                foreach (var renderer in renderers)
                {
                    var root = BoneRoot(renderer);
                    if (roots.Exists(root.IsChildOf)) continue;
                    roots.RemoveAll(other => other.IsChildOf(root));
                    roots.Add(root);
                }
                if (roots.Count == 1) return roots[0];
                why = "there is more than one skeleton. Place the effect on one of them, or set Skeleton. There are: " +
                    string.Join(", ", roots.ConvertAll(root => root.name)) + ".";
                return null;
            }
            why = "no Skinned Mesh Renderer was found. Place the effect on the character, or set Skeleton.";
            return null;
        }
    }
}
