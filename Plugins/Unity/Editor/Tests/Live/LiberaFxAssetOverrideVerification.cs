using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #141 Tune while playing on Unity: the editor transfers an asset over the Live Game link (the real spool endpoint
    // and Core's C ABI); only effects created from the asset afterwards play it, running ones keep their package, a
    // transfer naming an engine asset the game lacks is refused without changing anything, and a revoke restores the
    // asset's own package. RunPlayModeBatch also checks the development "override active" marker in the game loop.
    public static class LiberaFxAssetOverrideVerification
    {
        private const string PlayPending = "LiberaFx.AssetOverrideVerification.Pending";
        private const string PlayResult = "LiberaFx.AssetOverrideVerification.Result";
        private const string PlayStarted = "LiberaFx.AssetOverrideVerification.Started";
        private const string Cube = "/Engine/BasicShapes/Cube.Cube";
        // The asset in the game and the edited version the editor transfers carry the same asset identity.
        private static readonly byte[] Identity = { 0x14, 0x1a, 0x0e, 0x01, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0x01, 0x41 };
        private const string IdentityText = "141a0e01-0000-4000-8000-000000000141";

        [InitializeOnLoadMethod]
        private static void ResumePlayVerification()
        {
            EditorApplication.playModeStateChanged -= PlayChanged;
            EditorApplication.playModeStateChanged += PlayChanged;
            EditorApplication.update -= CheckTimeout;
            EditorApplication.update += CheckTimeout;
        }
        // Launch ONLY in the dedicated verification project, without -quit.
        public static void RunPlayModeBatch()
        {
            var expected = Environment.GetEnvironmentVariable("LIBERAFX_VERIFICATION_PROJECT");
            var actual = Directory.GetParent(Application.dataPath).FullName;
            Require(!string.IsNullOrEmpty(expected) && Path.GetFullPath(expected).TrimEnd('\\', '/') ==
                Path.GetFullPath(actual).TrimEnd('\\', '/'), "Refusing Play Mode outside the explicitly named isolated verification project.");
            SessionState.SetBool(PlayPending, true);
            SessionState.SetInt(PlayResult, 2);
            SessionState.SetString(PlayStarted, DateTime.UtcNow.Ticks.ToString());
            ResumePlayVerification();
            EditorApplication.EnterPlaymode();
        }
        private static void PlayChanged(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(PlayPending, false)) return;
            if (state == PlayModeStateChange.EnteredPlayMode)
                EditorApplication.delayCall += () => {
                    try { Require(Application.isPlaying, "Verification must execute in the real game loop."); RunBatch(); SessionState.SetInt(PlayResult, 0); }
                    catch (Exception error) { Debug.LogException(error); SessionState.SetInt(PlayResult, 2); }
                    finally { EditorApplication.ExitPlaymode(); }
                };
            else if (state == PlayModeStateChange.EnteredEditMode)
            {
                var result = SessionState.GetInt(PlayResult, 2);
                SessionState.SetBool(PlayPending, false);
                LiberaVerification.End(result);
            }
        }
        private static void CheckTimeout()
        {
            if (SessionState.GetBool(PlayPending, false) &&
                long.TryParse(SessionState.GetString(PlayStarted, ""), out var started) &&
                DateTime.UtcNow.Ticks - started > TimeSpan.FromMinutes(3).Ticks)
            {
                SessionState.SetBool(PlayPending, false);
                Debug.LogError("Asset override Play Mode verification timed out.");
                LiberaVerification.End(2);
            }
        }
        [Serializable] private sealed class Ids { public string position; }
        private static void Require(bool value, string error) { if (!value) throw new InvalidOperationException(error); }

        private static unsafe NativeResult WithId(byte[] package, byte[] identity, byte[] stamped, out ulong size)
        {
            fixed (byte* bytes = package, id = identity, target = stamped)
                return LiberaNative.libera_package_with_asset_id(bytes, (ulong)package.LongLength, id, target,
                    stamped == null ? 0 : (ulong)stamped.LongLength, out size);
        }

        private static byte[] Stamp(byte[] package)
        {
            var result = WithId(package, Identity, null, out var size);
            Require(result == NativeResult.InsufficientWork && size > (ulong)package.LongLength, "Stamp query: " + result);
            var stamped = new byte[size];
            result = WithId(package, Identity, stamped, out size);
            Require(result == NativeResult.Ok && size == (ulong)stamped.LongLength, "Stamp asset identity: " + result);
            return stamped;
        }

        public static void RunBatch()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_LIVE_FIXTURE_DIR");
            var root = Environment.GetEnvironmentVariable("LIBERAFX_LIVE_SESSION_ROOT");
            Require(!string.IsNullOrEmpty(directory) && Path.IsPathRooted(directory), "Supply absolute compiler fixture directory.");
            Require(!string.IsNullOrEmpty(root) && Directory.Exists(root), "Supply existing isolated private session root.");
            var ids = JsonUtility.FromJson<Ids>(File.ReadAllText(Path.Combine(directory, "Live.identities.json")));
            var own = Stamp(File.ReadAllBytes(Path.Combine(directory, "Live.before.lfxp")));
            var transferred = Stamp(File.ReadAllBytes(Path.Combine(directory, "Live.after.lfxp")));
            // The C# engine table matches LiberaLiveGameEngine: hasAsset appended after ready (8 + 9 pointers).
            Require(LiberaFxLiveGameSession.EngineHasAssetOffset == 8 + 9 * IntPtr.Size &&
                LiberaFxLiveGameSession.EngineTableSize == 8 + 10 * IntPtr.Size, "LiberaLiveGameEngine layout mismatch.");
            LiberaNative.libera_asset_override_revoke_all(out _);

            var owner = new GameObject("Asset override verification");
            owner.SetActive(false);
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            primitive.SetActive(false);
            var shader = Shader.Find("Unlit/Color");
            Require(shader && shader.isSupported, "Verification requires the supported Unlit/Color shader.");
            var material = new Material(shader);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(own);
            var effects = new System.Collections.Generic.List<GameObject>();
            var logs = new System.Collections.Generic.List<string>();
            Application.LogCallback capture = (message, _, _) => logs.Add(message);
            try
            {
                SetCube(bindings, primitive.GetComponent<MeshFilter>().sharedMesh, material);

                // Game code: make an effect from the asset (unchanged by #141).
                LiberaFxEffect Spawn(string name)
                {
                    var effect = new GameObject(name);
                    effect.SetActive(false);
                    effects.Add(effect);
                    var component = effect.AddComponent<LiberaFxEffect>();
                    Require(component.ConfigureForSession(asset, bindings) == NativeResult.Ok, name + ": configure failed.");
                    effect.SetActive(true); // Play refuses an effect that is switched off
                    var played = component.Play();
                    Require(played == NativeResult.Ok, name + " plays: " + played + " " + component.LastError);
                    Require(component.RenderStatistics.activeSubmissions == 1, name + ": no model draw submission.");
                    return component;
                }
                double X(LiberaFxEffect component)
                {
                    Require(component.ReadRootValue(ids.position, out var value) == NativeResult.Ok, "Position output missing.");
                    return value.W; // the fixture's Draw Matrix translation: Live.before x = 1, Live.after x = 3
                }

                var first = Spawn("BeforeTransfer");
                Require(X(first) == 1 && !first.IsPlayingAssetOverride, "Before a transfer the asset's own package plays.");

                // The editor's Transfer over the Live Game link.
                var endpoint = owner.AddComponent<LiberaFxLiveGameEndpoint>();
                endpoint.Configure(true, root, bindings);
                owner.SetActive(true);
                if (endpoint.Session == null) // Edit Mode runs no OnEnable for this MonoBehaviour: start it as Play Mode would
                    typeof(LiberaFxLiveGameEndpoint).GetMethod("OnEnable",
                        System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).Invoke(endpoint, null);
                var session = endpoint.Session;
                Require(session != null, "Endpoint failed: " + endpoint.LastError);
                var sequence = 0L;
                LiberaFxLiveGameEndpoint.Response Send(string operation, byte[] package, string target)
                {
                    var descriptorText = File.ReadAllText(Path.Combine(endpoint.EndpointDirectory, "endpoint.json"));
                    Require(descriptorText.Contains("\"assetOverride\":\"asset-override-v1\""), "Endpoint does not offer asset transfers.");
                    var descriptor = JsonUtility.FromJson<LiberaFxLiveGameEndpoint.Response>(descriptorText);
                    var command = new LiberaFxLiveGameEndpoint.Command { session = descriptor.session,
                        sequence = (++sequence).ToString(), operation = operation, label = "Live.after", asset = target,
                        packageBase64 = package == null ? null : Convert.ToBase64String(package) };
                    File.WriteAllText(Path.Combine(endpoint.EndpointDirectory, "request.json"), JsonUtility.ToJson(command));
                    endpoint.Pump(); endpoint.Pump();
                    var response = JsonUtility.FromJson<LiberaFxLiveGameEndpoint.Response>(
                        File.ReadAllText(Path.Combine(endpoint.EndpointDirectory, "response.json")));
                    Require(response.sequence == command.sequence, "Response did not correlate to the submitted operation.");
                    return response;
                }

                var accepted = Send("asset-override", transferred, null);
                Require(accepted.result == "Ok" && accepted.asset == IdentityText && accepted.overrides?.Length == 1 &&
                    accepted.overrides[0].asset == IdentityText, "Transfer accepted: " + accepted.result + " " + accepted.error);
                Require(LiberaFxAssetOverride.Count(out var revision) == 1, "One override active.");

                // The running effect keeps its package; the next one from the same asset plays the transferred package.
                Require(X(first) == 1 && !first.IsPlayingAssetOverride, "The running effect was touched by the transfer.");
                var second = Spawn("AfterTransfer");
                Require(second.IsPlayingAssetOverride && X(second) == 3, "The next effect does not play the transferred package.");

                // The engine glue answers the missing-asset check the endpoint asks before accepting a transfer.
                Require(session.HasAsset(LiberaFxAssetOverride.ModelKind, Cube), "Game has the bound cube mesh.");
                Require(session.HasAsset(LiberaFxAssetOverride.MaterialKind, "builtin:unlit-color"), "Game has the bound material.");
                Require(!session.HasAsset(LiberaFxAssetOverride.ModelKind, "Assets/LiberaMissing/Missing.fbx") &&
                    !session.HasAsset(LiberaFxAssetOverride.TextureKind, Cube) &&
                    !session.HasAsset(LiberaFxAssetOverride.MaterialKind, "00000000-0000-4000-8000-0000000000aa:2100000"),
                    "Game claims an asset it lacks.");
                // Without the cube binding the game lacks the transfer's mesh: refused, nothing changes.
                SetCube(bindings, null, material);
                Require(!session.HasAsset(LiberaFxAssetOverride.ModelKind, Cube), "Unbound cube still resolves.");
                var refused = Send("asset-override", own, null);
                Require(refused.result == "NodeNotFound" && !string.IsNullOrEmpty(refused.error) &&
                    LiberaFxAssetOverride.Count(out var unchanged) == 1 && unchanged == revision,
                    "A transfer naming a missing asset was not refused cleanly: " + refused.result + " " + refused.error);
                SetCube(bindings, primitive.GetComponent<MeshFilter>().sharedMesh, material);
                var stillTransferred = Spawn("AfterRefusal");
                Require(stillTransferred.IsPlayingAssetOverride && X(stillTransferred) == 3, "A refused transfer changed the override.");

                // The development marker: a log line per registry change (and the on-screen line) while overrides exist.
                if (Application.isPlaying)
                {
                    var marker = LiberaFxAssetOverride.Marker.Instance;
                    Require(marker, "No asset override marker in the development game.");
                    Application.logMessageReceived += capture;
                    Require(marker.Refresh() == 1, "Marker does not see the override.");
                    Application.logMessageReceived -= capture;
                }

                // Revoke: the next effect plays the asset's own package again; the transferred one keeps running.
                var revoked = Send("asset-revoke", null, IdentityText);
                Require(revoked.result == "Ok" && (revoked.overrides == null || revoked.overrides.Length == 0),
                    "Revoke: " + revoked.result + " " + revoked.error);
                var third = Spawn("AfterRevoke");
                Require(!third.IsPlayingAssetOverride && X(third) == 1, "After revoke the asset's own package does not play.");
                Require(second.IsPlayingAssetOverride && X(second) == 3 && X(first) == 1, "Revoke touched running effects.");
                if (Application.isPlaying)
                {
                    Application.logMessageReceived += capture;
                    Require(LiberaFxAssetOverride.Marker.Instance.Refresh() == 0, "Marker still reports an override.");
                    Application.logMessageReceived -= capture;
                    Require(logs.Count == 2 && logs[0].Contains("1 transferred asset override(s) active: Live.after") &&
                        logs[1].Contains("0 transferred asset override(s) active"),
                        "Marker log lines: " + string.Join(" | ", logs));
                }
                Debug.Log("PASS AssetOverride: transfer over the Live Game spool -> next effect plays it, running effects " +
                    "untouched; missing engine asset refused; revoke restores the asset's own package" +
                    (Application.isPlaying ? "; marker shown." : "."));
            }
            finally
            {
                Application.logMessageReceived -= capture;
                LiberaNative.libera_asset_override_revoke_all(out _);
                foreach (var effect in effects)
                {
                    var component = effect ? effect.GetComponent<LiberaFxEffect>() : null;
                    if (component) component.Stop();
                    Object.DestroyImmediate(effect);
                }
                var live = owner.GetComponent<LiberaFxLiveGameEndpoint>();
                if (live && live.Session != null)
                    typeof(LiberaFxLiveGameEndpoint).GetMethod("OnDisable",
                        System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic).Invoke(live, null);
                Object.DestroyImmediate(owner); Object.DestroyImmediate(primitive); Object.DestroyImmediate(material);
                Object.DestroyImmediate(bindings); Object.DestroyImmediate(asset);
            }
        }

        // The game's bindings: the fixture's cube (mesh absent when mesh is null) and its unlit material.
        private static void SetCube(LiberaFxUnityBindingAsset bindings, Mesh mesh, Material material)
        {
            var serialized = new SerializedObject(bindings);
            var assets = serialized.FindProperty("renderAssets");
            assets.arraySize = mesh ? 1 : 0;
            if (mesh)
            {
                var asset = assets.GetArrayElementAtIndex(0);
                asset.FindPropertyRelative("assetIdentity").stringValue = Cube;
                asset.FindPropertyRelative("mesh").objectReferenceValue = mesh;
                asset.FindPropertyRelative("defaultMaterials").arraySize = 1;
                asset.FindPropertyRelative("defaultMaterials").GetArrayElementAtIndex(0).objectReferenceValue = material;
                asset.FindPropertyRelative("defaultTintPropertyNames").arraySize = 1;
                asset.FindPropertyRelative("defaultTintPropertyNames").GetArrayElementAtIndex(0).stringValue = "_Color";
            }
            var materials = serialized.FindProperty("materials");
            materials.arraySize = 1;
            var binding = materials.GetArrayElementAtIndex(0);
            binding.FindPropertyRelative("assetIdentity").stringValue = "builtin:unlit-color";
            binding.FindPropertyRelative("material").objectReferenceValue = material;
            binding.FindPropertyRelative("tintPropertyName").stringValue = "_Color";
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }
    }
}
