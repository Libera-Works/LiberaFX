using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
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
                Check(LiberaEffectFrames.Now(component));
                var first = events.Single(item => item.EventKind == SpawnableHostEventKind.Spawn);
                Check(component.DispatchSignal(Id(ids, 0)));
                Check(LiberaEffectFrames.Now(component));
                Require(events.Count(item => item.EventKind == SpawnableHostEventKind.Spawn) == 2 &&
                    component.ActiveRenderScopeCount == 3, "Authored fixture did not create real root/two child scopes.");
                events.Clear();
                Check(component.NotifyChildEndRequest(first.ContainerId, first.InstanceId, Id(ids, 16)));
                Check(LiberaEffectFrames.Now(component));
                if (name == "ForceCurrent")
                {
                    Require(events.Count == 1 && events[0].EventKind == SpawnableHostEventKind.ForceTerminated,
                        "Authored Force synthesized a natural lifecycle event.");
                    Require(events[0].InstanceId == first.InstanceId && component.ActiveRenderScopeCount == 2 &&
                        !component.IsForceTerminated, "Authored ForceCurrent removed a sibling/root scope.");
                    events.Clear();
                    Check(component.DispatchSignal(Id(ids, 32)));
                    Check(LiberaEffectFrames.Now(component));
                }
                Require(component.IsForceTerminated && component.State == LiberaFxEffectState.Finished && component.ActiveRenderScopeCount == 0,
                    "Authored ForceEffect retained Unity render scope objects.");
                Check(component.Play());
                Require(!component.IsForceTerminated && component.ActiveRenderScopeCount == 2,
                    "A forced authored effect could not restart.");
            });
        }

    }
}
