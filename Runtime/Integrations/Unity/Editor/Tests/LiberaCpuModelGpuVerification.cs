using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #285 stage 2 (docs/design/render-graph-compute.md §1.1): a CPU Model Renderer with a GPU program draws through the
    /// GPU chain by vertex expansion. (1) Parity: for the model-draw Cube fixture the same live particles are drawn on the
    /// GPU route and on the CPU path; every expanded vertex must sit where the CPU path's instance matrix puts the model's
    /// vertex, and the custom UV (the last free channel) must carry the CPU path's _LiberaCustomData, 4 values as they
    /// are. (2) Mirrors: Direct Draw cubes placed with a mirroring Draw Matrix or Render Graph scale draw outside-in (a
    /// two-sided material colours front faces red, back faces green). Fixtures: LIBERAFX_CPU_MODEL_GPU_FIXTURES = the
    /// regen-fixtures.sh root. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaCpuModelGpuVerification
    {
        static readonly List<string> failures = new List<string>();
        static readonly int CustomDataId = Shader.PropertyToID("_LiberaCustomData");
        const string FacingShader = @"Shader ""Hidden/LiberaFxTest/Facing"" {
SubShader { Tags { ""RenderType""=""Opaque"" } Cull Off
Pass { CGPROGRAM
#pragma vertex vert
#pragma fragment frag
#include ""UnityCG.cginc""
float4 vert(float4 v : POSITION) : SV_POSITION { return UnityObjectToClipPos(v); }
fixed4 frag(float4 p : SV_POSITION, fixed facing : VFACE) : SV_Target { return facing > 0 ? fixed4(1, 0, 0, 1) : fixed4(0, 1, 0, 1); }
ENDCG } } }";

        public static void Run()
        {
            Exception failure = null;
            var previous = LiberaFxCpuSpriteGpu.Enabled;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally { LiberaFxCpuSpriteGpu.Enabled = previous; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("CPU model GPU route FAILED: " + failure);
            else Debug.Log("PASS: CPU models on the GPU chain (vertex expansion) match the CPU path and draw mirrors outside-in");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_CPU_MODEL_GPU_FIXTURES");
            Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Supply LIBERAFX_CPU_MODEL_GPU_FIXTURES.");
            Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var cube = primitive.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(primitive);
            var cameraObject = new GameObject("CPU model GPU camera") { tag = "MainCamera" };
            try
            {
                var camera = cameraObject.AddComponent<Camera>();
                cameraObject.transform.position = new Vector3(3, 2, 8);
                cameraObject.transform.LookAt(new Vector3(0, 1, 0));
                Parity(Path.Combine(root, "model-draw", "Cube.lfxp"), "/Game/LiberaFxSamples/Cube.Cube", "builtin:unlit-color", cube, 45);
                Parity(Path.Combine(root, "direct-model.lfxp"), "/Engine/BasicShapes/Cube.Cube", null, cube, 1);
                // A model with positions only (no normals, no tangents, no UVs): its expansion has no frame stream, and the
                // kernel's unused streams must not alias the position stream (they did: the copies kept the Mesh's
                // uninitialised vertices; found by LiberaFluid2DDrawConsumersVerification).
                var bare = new Mesh { name = "positions only", vertices = cube.vertices, triangles = cube.triangles };
                try { Parity(Path.Combine(root, "direct-model.lfxp"), "/Engine/BasicShapes/Cube.Cube", null, bare, 1); }
                finally { Object.DestroyImmediate(bare); }
                var shader = ShaderUtil.CreateShaderAsset(FacingShader);
                Require(shader && shader.isSupported, "The facing test shader does not compile.");
                var material = new Material(shader);
                try
                {
                    foreach (var fixture in new[] { "spawnable.adapter.lfxp", "spawnable.opaque-mirrored-local.lfxp",
                                 "spawnable.model-mirrored-render.lfxp" })
                        Mirrors(Path.Combine(root, "spawnable", fixture), cube, material, camera);
                }
                finally
                {
                    Object.DestroyImmediate(material);
                    Object.DestroyImmediate(shader);
                }
            }
            finally
            {
                Object.DestroyImmediate(cameraObject);
            }
        }

        // Plays path with meshes bound by identity (each drawn with material by default) and, when materialIdentity is
        // set, material bound to it with its Color parameter on _Color (the model-draw fixture's builtin:unlit-color).
        static (LiberaFxSpawnableComponent component, GameObject owner, LiberaFxSpawnableAsset asset, LiberaFxUnityBindingAsset bindings)
            Play(string path, Material material, string materialIdentity, params (string identity, Mesh mesh)[] meshes)
        {
            Require(File.Exists(path), "Missing fixture " + path);
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var serialized = new SerializedObject(bindings);
            var assets = serialized.FindProperty("renderAssets");
            assets.arraySize = meshes.Length;
            for (var index = 0; index < meshes.Length; ++index)
            {
                var item = assets.GetArrayElementAtIndex(index);
                item.FindPropertyRelative("assetIdentity").stringValue = meshes[index].identity;
                item.FindPropertyRelative("mesh").objectReferenceValue = meshes[index].mesh;
                var defaults = item.FindPropertyRelative("defaultMaterials");
                defaults.arraySize = 1;
                defaults.GetArrayElementAtIndex(0).objectReferenceValue = material;
            }
            if (materialIdentity != null)
            {
                var materials = serialized.FindProperty("materials");
                materials.arraySize = 1;
                var binding = materials.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("assetIdentity").stringValue = materialIdentity;
                binding.FindPropertyRelative("material").objectReferenceValue = material;
                binding.FindPropertyRelative("tintPropertyName").stringValue = "_Color";
                var mappings = binding.FindPropertyRelative("parameterMappings");
                mappings.arraySize = 1;
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("authoredName").stringValue = "Color";
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("unityPropertyName").stringValue = "_Color";
            }
            serialized.ApplyModifiedPropertiesWithoutUndo();
            var owner = new GameObject("CPU model GPU " + Path.GetFileNameWithoutExtension(path));
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, path + ": configuration failed.");
            owner.SetActive(true);
            LiberaFxCpuSpriteGpu.Enabled = true;
            Require(component.Play() == NativeResult.Ok, path + " does not play: " + component.LastError);
            return (component, owner, asset, bindings);
        }

        static void Release((LiberaFxSpawnableComponent component, GameObject owner, LiberaFxSpawnableAsset asset,
            LiberaFxUnityBindingAsset bindings) played)
        {
            LiberaFxCpuSpriteGpu.Enabled = true;
            played.component.Stop();
            Object.DestroyImmediate(played.owner);
            Object.DestroyImmediate(played.asset);
            Object.DestroyImmediate(played.bindings);
        }

        static List<LiberaFxCpuParticleRenderInstance> Models(LiberaFxSpawnableComponent component)
        {
            var models = new List<LiberaFxCpuParticleRenderInstance>();
            foreach (var candidate in component.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics ??
                         (IReadOnlyList<LiberaFxCpuParticleRenderInstance>)Array.Empty<LiberaFxCpuParticleRenderInstance>())
                if (candidate.Model != null) models.Add(candidate);
            return models;
        }

        static void Parity(string path, string identity, string materialIdentity, Mesh cube, int frames)
        {
            var name = Path.GetFileNameWithoutExtension(path);
            var material = new Material(Shader.Find("Unlit/Color"));
            var played = Play(path, material, materialIdentity, (identity, cube));
            try
            {
                for (var frame = 1; frame <= frames; ++frame)
                    Require(played.component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + played.component.LastError);
                var models = Models(played.component);
                if (!Check(models.Count > 0, name + ": no CPU model renderer")) return;
                var renderer = models[0];
                var model = renderer.Model;
                var host = played.component.PreviewHost;
                UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests(); // so this update measures the reach (#307)
                renderer.Update(host, null, 0);
                if (!Check(model.Route == "expanded", name + ": the model stays on the CPU path (" + model.CpuReason + ")")) return;
                Check(played.component.RenderStatistics.cpuModelExpandedDraws > 0, name + ": statistics count no expanded model draw");
                var count = model.ActiveParticles;
                if (!Check(count > 0, name + ": no live particles")) return;
                Check(model.CustomDataChannel == 7, name + ": the custom data rides UV channel " + model.CustomDataChannel + ", not 7");
                model.Expansion.Read(count, out var gpuPositions, out var gpuCustom);
                // #307: the reach is measured on the GPU; Core's rule over the same instances is the reference.
                renderer.ReachForDiagnostics(out var measured, out var reference);
                Debug.Log("OBS " + name + ": reach GPU " + measured + ", Core " + reference);
                Check(reference >= 0 && Math.Abs(measured - reference) <= 1e-4 * Math.Max(1, reference),
                    name + ": the GPU measures a reach of " + measured + ", Core " + reference);
                LiberaFxCpuSpriteGpu.Enabled = false;
                renderer.Update(host, null, 0);
                Check(model.Route == "cpu", name + ": the switch keeps the model on the GPU route");
                var submissions = model.Submissions;
                if (!Check(submissions.Count == count, name + ": CPU path " + submissions.Count + " submissions, GPU " + count + " copies"))
                    return;
                var vertices = cube.vertices;
                var worst = 0.0;
                var failed = 0;
                string first = null;
                for (var copy = 0; copy < count; ++copy)
                {
                    var matrix = submissions[copy].matrix;
                    var custom = submissions[copy].properties.GetVector(CustomDataId);
                    for (var vertex = 0; vertex < vertices.Length; ++vertex)
                    {
                        var index = copy * vertices.Length + vertex;
                        var expected = matrix.MultiplyPoint3x4(vertices[vertex]);
                        var difference = (expected - gpuPositions[index]).magnitude / Math.Max(1.0, expected.magnitude);
                        worst = Math.Max(worst, difference);
                        if (difference > 2e-4 && failed++ == 0)
                            first = "copy " + copy + " vertex " + vertex + ": CPU " + expected.ToString("G6") + ", GPU " + gpuPositions[index].ToString("G6");
                        if (gpuCustom.Length > index && (gpuCustom[index] - custom).magnitude > 1e-4f && failed++ == 0)
                            first = "copy " + copy + " custom UV: CPU " + custom + ", GPU " + gpuCustom[index];
                    }
                }
                Debug.Log("OBS " + name + ": copies " + count + ", worst " + worst.ToString("G3") + ", failures " + failed);
                Check(failed == 0, name + ": the expanded copies differ from the CPU path (" + first + ")");
            }
            finally
            {
                Release(played);
                Object.DestroyImmediate(material);
            }
        }

        // Each Direct Draw cube seen from +z and -z: front faces only (red), never an inside-out box (green).
        static void Mirrors(string path, Mesh cube, Material material, Camera camera)
        {
            var name = Path.GetFileNameWithoutExtension(path);
            var tiny = new Mesh { name = "far away", vertices = new[] { Vector3.zero, Vector3.right * 1e-3f, Vector3.up * 1e-3f },
                triangles = new[] { 0, 1, 2 } };
            var played = Play(path, material, null, ("/Engine/BasicShapes/Cube.Cube", cube), ("/Game/Tests/Transparent", tiny));
            var target = new RenderTexture(160, 160, 24);
            var pixels = new Texture2D(160, 160, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                Require(played.component.AdvancePreview(0.01) == NativeResult.Ok, name + ": advance failed: " + played.component.LastError);
                var host = played.component.PreviewHost;
                foreach (var renderer in Models(played.component))
                {
                    renderer.Update(host, null, 0);
                    Check(renderer.Model.Route == "expanded", name + ": a Direct Draw model stays on the CPU path (" + renderer.Model.CpuReason + ")");
                }
                camera.orthographic = true;
                camera.orthographicSize = 1.5f;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.targetTexture = target;
                foreach (var side in new[] { 1f, -1f })
                {
                    camera.transform.position = new Vector3(0, 0, 5 * side);
                    camera.transform.rotation = Quaternion.LookRotation(new Vector3(0, 0, -side));
                    camera.Render();
                    RenderTexture.active = target;
                    pixels.ReadPixels(new Rect(0, 0, 160, 160), 0, 0);
                    pixels.Apply();
                    LiberaTestCapture.Save(pixels, name + (side > 0 ? "-front" : "-back"));
                    int red = 0, green = 0;
                    foreach (var color in pixels.GetPixels32())
                    {
                        if (color.r > 128 && color.g < 50) ++red;
                        else if (color.g > 128 && color.r < 50) ++green;
                    }
                    Debug.Log("OBS " + name + " from " + (side > 0 ? "+z" : "-z") + ": red " + red + ", green " + green);
                    Check(red > 200 && green * 50 <= red, name + " from " + (side > 0 ? "+z" : "-z") + " is not drawn outside-in (red " +
                        red + ", green " + green + ")");
                }
            }
            finally
            {
                camera.targetTexture = null;
                camera.orthographic = false;
                RenderTexture.active = previous;
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(tiny);
                Release(played);
            }
        }

        static bool Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
            return condition;
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
