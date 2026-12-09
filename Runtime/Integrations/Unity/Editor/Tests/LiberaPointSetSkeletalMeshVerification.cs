using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Skeletal Mesh Point Sets (#103 phase 5), as Unreal's Libera.Runtime.PointSetSkeletalMesh: the GPU Point Set
    /// fixture on the Skeletal Mesh "Assets/LiberaSkeletalTest.asset", bound to Unity's 1 m cube skinned to one bone of
    /// a Skinned Mesh Renderer. The bone is raised 2 m before play; every GPU particle spawns on the raised cube.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPointSetSkeletalMeshVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetSkeletalMeshVerification
    {
        const string Key = "LiberaPointSetSkeletalMeshVerification.Active";
        // gpu-skeletal-bones-unity.lfxp: a second cube whose +x half is skinned to "Hand_L", weighted by that bone group,
        // with a blend shape "Lift" (+3 y) at full weight: morphs move the points before skinning.
        static LiberaFxSpawnableComponent effect, bonesEffect;
        static float startTime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "point-set-skeletal-mesh-verification.txt");

        static LiberaPointSetSkeletalMeshVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-skeletal-mesh-unity.lfxp"));
                bytes[24] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var node = File.ReadAllText(Path.Combine(directory, "gpu-point-set.node.txt")).Trim();
                var camera = new GameObject("Point Set camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 1, sizeScale = 1 } });
                var cube = UnityEngine.Object.Instantiate(Resources.GetBuiltinResource<Mesh>("Cube.fbx"));
                var weights = new BoneWeight[cube.vertexCount];
                for (var i = 0; i < weights.Length; ++i) weights[i] = new BoneWeight { boneIndex0 = 0, weight0 = 1 };
                cube.boneWeights = weights;
                cube.bindposes = new[] { Matrix4x4.identity };
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "Assets/LiberaSkeletalTest.asset", mesh = cube } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Skinned cube");
                owner.SetActive(false);
                var bone = new GameObject("Bone").transform;
                bone.SetParent(owner.transform, false);
                bone.localPosition = new Vector3(0, 2, 0);
                var skinned = owner.AddComponent<SkinnedMeshRenderer>();
                skinned.sharedMesh = cube;
                skinned.bones = new[] { bone };
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);

                // Bone groups: x > 0 on "Hand_L", the rest on "Root"; both bones at rest, so the cube does not move.
                var halves = UnityEngine.Object.Instantiate(Resources.GetBuiltinResource<Mesh>("Cube.fbx"));
                var vertices = halves.vertices;
                var split = new BoneWeight[halves.vertexCount];
                for (var i = 0; i < split.Length; ++i) split[i] = new BoneWeight { boneIndex0 = vertices[i].x > 0 ? 1 : 0, weight0 = 1 };
                halves.boneWeights = split;
                halves.bindposes = new[] { Matrix4x4.identity, Matrix4x4.identity };
                var lift = new Vector3[halves.vertexCount];
                for (var i = 0; i < lift.Length; ++i) lift[i] = new Vector3(0, 3, 0);
                halves.AddBlendShapeFrame("Lift", 100, lift, null, null);
                var bonesBindings = UnityEngine.Object.Instantiate(bindings);
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bonesBindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "Assets/LiberaSkeletalTest.asset", mesh = halves } });
                var bonesBytes = File.ReadAllBytes(Path.Combine(directory, "gpu-skeletal-bones-unity.lfxp"));
                bonesBytes[24] = 0;
                var bonesAsset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                bonesAsset.SetPackageBytes(bonesBytes);
                var bonesOwner = new GameObject("Two-bone cube");
                bonesOwner.SetActive(false);
                var root = new GameObject("Root").transform;
                root.SetParent(bonesOwner.transform, false);
                var hand = new GameObject("Hand_L").transform;
                hand.SetParent(bonesOwner.transform, false);
                var bonesRenderer = bonesOwner.AddComponent<SkinnedMeshRenderer>();
                bonesRenderer.sharedMesh = halves;
                bonesRenderer.bones = new[] { root, hand };
                bonesRenderer.SetBlendShapeWeight(0, 100);
                bonesEffect = bonesOwner.AddComponent<LiberaFxSpawnableComponent>();
                Require(bonesEffect.ConfigureForSession(bonesAsset, bonesBindings) == NativeResult.Ok, "Configure bones: " + bonesEffect.LastError);
                bonesOwner.SetActive(true);
                Require(bonesEffect.Play() == NativeResult.Ok, "Play bones: " + bonesEffect.LastError);
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.time < startTime + 0.5f) return; // batchmode frames are short: wait in game time
            EditorApplication.update -= Check;
            try
            {
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.alive != 0).ToArray();
                Vector3 Position(LiberaGpuParticle p) => new Vector3(p.positionAge.x, p.positionAge.y, p.positionAge.z);
                Vector3 Normal(LiberaGpuParticle p) => new Vector3(p.color.x, p.color.y, p.color.z);
                var raised = alive.Count(p => Mathf.Abs(Position(p).x) <= .501f && Mathf.Abs(Position(p).z) <= .501f &&
                    Position(p).y >= 1.499f && Position(p).y <= 2.501f);
                var report = $"alive {alive.Length}, on the raised cube {raised}";
                if (alive.Length > 0) report += $", particle 0 {Position(alive[0])}";
                report += "\n";
                Require(alive.Length == 64, "Every particle is alive: " + report);
                Require(raised == 64, "Every particle spawns on the posed (raised) cube: " + report);
                // The -x face is all "Root": weight 0, never picked; the +x face is all "Hand_L".
                var bonesGpu = bonesEffect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(bonesGpu.Length == 1, "The bone group effect runs one GPU Particle.");
                var bonesParticles = new LiberaGpuParticle[bonesGpu[0].Capacity];
                bonesGpu[0].ReadbackForDiagnostics(bonesParticles);
                var bonesAlive = bonesParticles.Where(p => p.alive != 0).ToArray();
                var leftFace = bonesAlive.Count(p => Mathf.Abs(p.positionAge.x + .5f) < 1e-3f);
                var rightFace = bonesAlive.Count(p => Mathf.Abs(p.positionAge.x - .5f) < 1e-3f);
                var lifted = bonesAlive.Count(p => p.positionAge.y >= 2.499f && p.positionAge.y <= 3.501f);
                report += $"bone group: alive {bonesAlive.Length}, -x face {leftFace}, +x face {rightFace}, lifted by the blend shape {lifted}\n";
                Require(bonesAlive.Length == 64 && leftFace == 0 && rightFace > 0, "The bone group Hand_L never emits from the Root face: " + report);
                Require(lifted == 64, "The blend shape Lift moves every point up 3: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Skeletal Mesh Point Sets match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
