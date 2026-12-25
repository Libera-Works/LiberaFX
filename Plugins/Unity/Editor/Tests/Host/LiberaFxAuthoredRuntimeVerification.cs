using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    public static class LiberaFxAuthoredRuntimeVerification
    {
        [Serializable] private sealed class QualityIds { public string quality; public string result; }
        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
        private static void Check(NativeResult result) => Require(result == NativeResult.Ok, result.ToString());

        public static void RunBatch()
        {
            var project = Environment.GetEnvironmentVariable("LIBERAFX_VERIFICATION_PROJECT");
            Require(!string.IsNullOrEmpty(project) && Path.GetFullPath(project).TrimEnd('\\') ==
                Path.GetFullPath(Directory.GetParent(Application.dataPath).FullName).TrimEnd('\\'),
                "Run only in the explicitly named isolated verification project.");
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_LIFECYCLE_FIXTURE_DIR");
            var qualityDirectory = Environment.GetEnvironmentVariable("LIBERAFX_QUALITY_FIXTURE_DIR");
            Require(Path.IsPathRooted(directory ?? "") && Path.IsPathRooted(qualityDirectory ?? ""),
                "Supply absolute compiler-produced lifecycle and quality fixtures.");
            VerifyQuality(qualityDirectory);
            VerifyRenderer(qualityDirectory);
            foreach (var name in new[] { "ForceCurrent", "ForceEffect" }) VerifyForce(directory, name);
            VerifyPreset(directory);
            VerifyRenderedPreset(directory);
            Debug.Log("PASS AuthoredRuntime: LIBERA FX quality tier from the game, compiled quality/value Signals, " +
                "authored scoped Force with real component scope cleanup, single-instance phase preset.");
        }

        // #391: the renderer it reports to Core, by its id in the engine definition; the host passes on only a change.
        private static void VerifyRenderer(string directory)
        {
            var expected = GraphicsSettings.currentRenderPipeline ? "urp" : "builtin";
            Require(LiberaFxGraphics.RendererId() == expected && ReferenceEquals(LiberaFxGraphics.RendererId(), LiberaFxGraphics.RendererId()),
                "The renderer in use is " + expected + ", not " + LiberaFxGraphics.RendererId() + ".");
            using (var host = new NativeSpawnableHost(File.ReadAllBytes(Path.Combine(directory, "AuthoredQuality.lfxp"))))
            {
                Check(host.SetRenderer(LiberaFxGraphics.RendererId(), out var first));
                Check(host.SetRenderer(LiberaFxGraphics.RendererId(), out var again));
                Check(host.GetRendererWarning(out var warning));
                Require(first && !again && warning.Length == 0, "The renderer is passed on once, and this package has no Feature Levels.");
            }
        }

        private static void VerifyQuality(string directory)
        {
            var ids = JsonUtility.FromJson<QualityIds>(File.ReadAllText(Path.Combine(directory, "AuthoredQuality.json")));
            var package = File.ReadAllBytes(Path.Combine(directory, "AuthoredQuality.lfxp"));
            var previous = LiberaFxQuality.Tier;
            try
            {
                foreach (var tier in new[] { HostQualityTier.Low, HostQualityTier.High })
                using (var host = new NativeSpawnableHost(package))
                {
                    LiberaFxQuality.Tier = (int)tier;
                    var snapshot = LiberaFxQuality.Read((ulong)Time.frameCount);
                    Require(snapshot.Availability == HostQualityAvailability.Known && snapshot.Tier == tier &&
                        snapshot.Source == HostQualitySource.HostPolicy, "The game's LIBERA FX tier was not published.");
                    Check(host.SetHostQuality(snapshot));
                    Check(host.Advance(0, 0));
                    Check(host.ReadRootValue(ids.quality, out var condition));
                    Check(host.ReadRootValue(ids.result, out var value));
                    Require(condition.X == (tier == HostQualityTier.High ? 1 : 0) && value.X == 2,
                        "Compiled quality branch or per-arrival Vector4 propagation failed in Unity.");
                }
                // #146: Unity's QualitySettings are never read; without a game tier (and no profile) it is Unprovided.
                LiberaFxQuality.Tier = -1;
                var level = QualitySettings.GetQualityLevel();
                QualitySettings.SetQualityLevel(0, false);
                var unprovided = LiberaFxQuality.Read(1);
                QualitySettings.SetQualityLevel(level, false);
                Require(unprovided.Availability == HostQualityAvailability.Unprovided,
                    "Unity's quality level must not become a LIBERA FX tier.");
                var preview = LiberaFxQuality.Read(2, overrideTier: 4);
                Require(preview.Availability == HostQualityAvailability.Known && preview.Tier == HostQualityTier.Cinematic,
                    "The editor preview tier must win.");
                var profiled = LiberaFxQuality.Read(3, profileDefaultTier: 1);
                Require(profiled.Tier == HostQualityTier.Medium && profiled.Source == HostQualitySource.PlatformPolicy,
                    "The profile default tier must apply when the game sets none.");
                LiberaFxQuality.Tier = 9;
                Require(LiberaFxQuality.Tier == -1, "An out-of-range tier must read as not provided.");
            }
            finally
            {
                LiberaFxQuality.Tier = previous;
            }
        }

        private static string Id(byte[] bytes, int offset)
        {
            return Guid.ParseExact(BitConverter.ToString(bytes, offset, 16).Replace("-", ""), "N").ToString("D");
        }

        private static void WithComponent(byte[] bytes, Action<GameObject, LiberaFxEffect> action,
            LiberaFxUnityBindingAsset suppliedBindings = null)
        {
            var owner = new GameObject("LIBERA FX authored isolated verification");
            owner.SetActive(false);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = suppliedBindings ? suppliedBindings : ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            try
            {
                package.SetPackageBytes(bytes);
                var component = owner.AddComponent<LiberaFxEffect>();
                Check(component.ConfigureForSession(package, bindings));
                owner.SetActive(true);
                action(owner, component);
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(package);
                if (!suppliedBindings) Object.DestroyImmediate(bindings);
            }
        }

        private static void VerifyForce(string directory, string name)
        {
            var ids = File.ReadAllBytes(Path.Combine(directory, name + ".ids"));
            WithComponent(File.ReadAllBytes(Path.Combine(directory, name + ".lfxp")), (owner, component) => {
                var events = new List<SpawnableHostEvent>();
                component.HostEventReceived += events.Add;
                Check(component.Play());
                var first = events.Single(item => item.EventKind == SpawnableHostEventKind.Spawn);
                Check(component.DispatchSignal(Id(ids, 0)));
                Require(events.Count(item => item.EventKind == SpawnableHostEventKind.Spawn) == 2 &&
                    component.ActiveRenderScopeCount == 3, "Authored fixture did not create real root/two child scopes.");
                events.Clear();
                Check(component.NotifyChildEndRequest(first.ContainerId, first.InstanceId, Id(ids, 16)));
                Require(events.Count == 1 && events[0].EventKind == SpawnableHostEventKind.ForceTerminated,
                    "Authored Force synthesized a natural lifecycle event.");
                if (name == "ForceCurrent")
                {
                    Require(events[0].InstanceId == first.InstanceId && component.ActiveRenderScopeCount == 2 &&
                        !component.IsForceTerminated, "Authored ForceCurrent removed a sibling/root scope.");
                    events.Clear();
                    Check(component.DispatchSignal(Id(ids, 32)));
                    Require(events.Count == 1 && events[0].InstanceId == 0,
                        "Authored root ForceEffect did not invalidate the effect.");
                }
                Require(component.IsForceTerminated && component.ActiveRenderScopeCount == 0,
                    "Authored ForceEffect retained Unity render scope objects.");
                Check(component.Play());
                Require(!component.IsForceTerminated && component.ActiveRenderScopeCount == 2,
                    "A forced authored effect could not restart.");
            });
        }

        private static void VerifyPreset(string directory)
        {
            // The package is an LFXP container; the root program is the LFXB bytecode inside it.
            var program = File.ReadAllBytes(Path.Combine(directory, "PhasePreset.lfxp"));
            var start = -1;
            for (var at = 0; at + 4 <= program.Length && start < 0; ++at)
                if (program[at] == (byte)'L' && program[at + 1] == (byte)'F' && program[at + 2] == (byte)'X' && program[at + 3] == (byte)'B') start = at;
            Require(start >= 0, "Preset package carries no LFXB program.");
            // Compact typed LFXB (#144): a 32-byte header (node count at 8), then the NODE block (16-byte node IDs)
            // and the SMAP block (16-byte node records, node kind at byte 9: CurrentPhase 9, PhaseTime 10).
            var phase = "";
            var clock = "";
            var count = (int)BitConverter.ToUInt32(program, start + 8);
            var ids = start + 32;
            Require(Encoding.ASCII.GetString(program, ids, 4) == "NODE", "Preset program has no NODE block.");
            var map = ids + 8 + BitConverter.ToInt32(program, ids + 4);
            Require(Encoding.ASCII.GetString(program, map, 4) == "SMAP", "Preset program has no SMAP block.");
            for (var index = 0; index < count; ++index)
            {
                var kind = program[map + 8 + index * 16 + 9];
                if (kind == 9) phase = Id(program, ids + 8 + index * 16);
                if (kind == 10) clock = Id(program, ids + 8 + index * 16);
            }
            Require(phase != "" && clock != "", "Preset lost its authored phase nodes.");
            WithComponent(File.ReadAllBytes(Path.Combine(directory, "PhasePreset.lfxp")), (owner, component) => {
                Check(component.Play());
                var flags = BindingFlags.Instance | BindingFlags.NonPublic;
                var elapsed = typeof(LiberaFxEffect).GetField("realElapsed", flags);
                var update = typeof(LiberaFxEffect).GetMethod("LateUpdate", flags);
                void At(double time, double expected)
                {
                    elapsed.SetValue(component, time - Time.deltaTime);
                    update.Invoke(component, null);
                    Check(component.ReadRootValue(phase, out var value));
                    Require(value.X == expected && component.State != LiberaFxEffectState.Finished,
                        $"Single-instance phase preset selected the wrong phase or destroyed implicitly: at {time} s phase {value.X} (expected {expected}), finished {component.State == LiberaFxEffectState.Finished}.");
                }
                At(0, 0);
                At(1, 0);
                At(1.5, 1);
                At(4, 1);
                At(4.5, 2);
                At(100, 2);
                Check(component.ReadRootValue(clock, out var phaseTime));
                Require(phaseTime.X == 96 && component.ActiveRenderScopeCount == 1,
                    "End phase clock/lifetime or single-instance ownership changed.");
            });
        }

        private static void VerifyRenderedPreset(string directory)
        {
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            primitive.SetActive(false);
            var material = new Material(Shader.Find("Unlit/Color"));
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var cameraObject = new GameObject("LIBERA FX isolated phase camera");
            var target = new RenderTexture(128, 128, 24, RenderTextureFormat.ARGB32);
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                var serialized = new SerializedObject(bindings);
                var assets = serialized.FindProperty("renderAssets");
                assets.arraySize = 1;
                var asset = assets.GetArrayElementAtIndex(0);
                asset.FindPropertyRelative("assetIdentity").stringValue = "/Engine/BasicShapes/Cube.Cube";
                asset.FindPropertyRelative("mesh").objectReferenceValue = primitive.GetComponent<MeshFilter>().sharedMesh;
                var defaults = asset.FindPropertyRelative("defaultMaterials");
                defaults.arraySize = 1;
                defaults.GetArrayElementAtIndex(0).objectReferenceValue = material;
                var names = asset.FindPropertyRelative("defaultTintPropertyNames");
                names.arraySize = 1;
                names.GetArrayElementAtIndex(0).stringValue = "_Color";
                var materials = serialized.FindProperty("materials");
                materials.arraySize = 1;
                var binding = materials.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("assetIdentity").stringValue = "builtin:unlit-color";
                binding.FindPropertyRelative("material").objectReferenceValue = material;
                binding.FindPropertyRelative("tintPropertyName").stringValue = "_Color";
                var mappings = binding.FindPropertyRelative("parameterMappings");
                mappings.arraySize = 1;
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("authoredName").stringValue = "Color";
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("unityPropertyName").stringValue = "_Color";
                serialized.ApplyModifiedPropertiesWithoutUndo();
                var camera = cameraObject.AddComponent<Camera>();
                camera.enabled = false;
                camera.transform.position = new Vector3(0, 0, -6);
                camera.orthographic = true;
                camera.orthographicSize = 3;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.cullingMask = 1 << 31;
                camera.targetTexture = target;
                target.Create();
                WithComponent(File.ReadAllBytes(Path.Combine(directory, "PhasePresetRender.lfxp")), (owner, component) => {
                    Check(component.Play());
                    foreach (var transform in owner.GetComponentsInChildren<Transform>(true))
                        transform.gameObject.layer = 31;
                    var flags = BindingFlags.Instance | BindingFlags.NonPublic;
                    var elapsed = typeof(LiberaFxEffect).GetField("realElapsed", flags);
                    var update = typeof(LiberaFxEffect).GetMethod("LateUpdate", flags);
                    Sample(0, 0);
                    Sample(1, 0);
                    Sample(1.5, 1);
                    Sample(4, 1);
                    Sample(4.5, 2);
                    Sample(100, 2);
                    Require(component.ActiveRenderScopeCount == 1 && component.State != LiberaFxEffectState.Finished,
                        "Rendered phase group spawned extra instances or acquired an implicit lifetime.");
                    void Sample(double time, int phase)
                    {
                        elapsed.SetValue(component, time - Time.deltaTime);
                        update.Invoke(component, null);
                        camera.Render();
                        RenderTexture.active = target;
                        pixels.ReadPixels(new Rect(0, 0, 128, 128), 0, 0);
                        pixels.Apply();
                        LiberaTestCapture.Save(pixels, "pixels");
                        var visible = pixels.GetPixels32().Count(pixel => phase == 0
                            ? pixel.r > 128 && pixel.g < 32 && pixel.b < 32
                            : phase == 1 ? pixel.g > 128 && pixel.r < 32 && pixel.b < 32
                            : pixel.b > 128 && pixel.r < 32 && pixel.g < 32);
                        Require(visible > 32, "Authored phase " + phase + " did not reach actual Unity camera pixels.");
                    }
                }, bindings);
            }
            finally
            {
                RenderTexture.active = previous;
                Object.DestroyImmediate(cameraObject);
                Object.DestroyImmediate(primitive);
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(bindings);
                Object.DestroyImmediate(material);
            }
        }
    }
}
