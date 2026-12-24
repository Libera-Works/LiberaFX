#if UNITY_5_3_OR_NEWER
using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #141 Tune while playing: the Unity glue for Core's asset overrides (liberafx/Package.h).
    /// The editor transfers an effect asset over the Live Game link; Core keeps it until the game exits or the editor
    /// revokes it. Effects created from that asset afterwards play the transferred package; running effects are never
    /// touched. Development builds only (the editor and DEVELOPMENT_BUILD players); other builds play the asset's own
    /// bytes and never ask Core.
    /// </summary>
    public static class LiberaFxAssetOverride
    {
        // LiberaResult values (liberafx/LiberaFX.h) and LIBERA_ENGINE_ASSET_* (liberafx/Package.h).
        internal const uint ModelKind = 0, TextureKind = 1, MaterialKind = 2;

        /// <summary>The package an effect created now from these asset bytes plays: the transferred override of
        /// the asset when the editor sent one, otherwise the bytes themselves.</summary>
        public static byte[] PlayedPackage(byte[] assetBytes) => PlayedPackage(assetBytes, out _);

        public static byte[] PlayedPackage(byte[] assetBytes, out bool overridden)
        {
            overridden = false;
#if UNITY_EDITOR || DEVELOPMENT_BUILD
            if (assetBytes == null || assetBytes.Length == 0) return assetBytes;
            if (libera_asset_override_count(out var count, out var revision) != NativeResult.Ok || count == 0)
                return assetBytes;
            lock (Played)
            {
                // One copy per asset bytes and registry revision, so repeated spawns share it (and Core's prepared
                // cache sees the same bytes).
                if (Played.TryGetValue(assetBytes, out var cached) && cached.Revision == revision)
                {
                    overridden = cached.Bytes != null;
                    return cached.Bytes ?? assetBytes;
                }
                var copy = CopyForPackage(assetBytes);
                Played.AddOrUpdate(assetBytes, new PlayedEntry { Revision = revision, Bytes = copy });
                overridden = copy != null;
                return copy ?? assetBytes;
            }
#else
            return assetBytes;
#endif
        }

        /// <summary>How many transferred overrides the game holds, and the registry revision.</summary>
        public static int Count(out ulong revision)
        {
            revision = 0;
            return libera_asset_override_count(out var count, out revision) == NativeResult.Ok ? (int)count : 0;
        }

        /// <summary>The overrides' labels (the editor document names), in registry order.</summary>
        public static string[] Labels()
        {
            var labels = new List<string>();
            var buffer = new byte[256];
            for (var index = 0u; ; ++index)
            {
                var info = new NativeInfo { StructSize = (uint)Marshal.SizeOf<NativeInfo>() };
                if (libera_asset_override_info(index, ref info, buffer, (ulong)buffer.Length, out var bytes) != NativeResult.Ok)
                    break;
                labels.Add(Encoding.UTF8.GetString(buffer, 0, (int)Math.Min(bytes, (ulong)buffer.Length)));
            }
            return labels.ToArray();
        }

        /// <summary>
        /// Whether the game can resolve the engine asset a transferred package names, the way Unity's renderers do:
        /// the bindings the game supplies, then every loaded effect asset's resolved bindings and resource overrides
        /// and every loaded binding asset, then (in the editor only) the identity itself as the importer resolves it.
        /// </summary>
        public static bool GameHasAsset(uint kind, string identity, LiberaFxUnityBindingAsset bindings) =>
            Resolve(kind, identity, bindings) != null;

        internal static Object Resolve(uint kind, string identity, LiberaFxUnityBindingAsset bindings)
        {
            if (string.IsNullOrEmpty(identity) || kind > MaterialKind) return null;
            var found = FromBindings(kind, identity, bindings);
            if (found) return found;
            foreach (var asset in Resources.FindObjectsOfTypeAll<LiberaFxEffectAsset>())
            {
                found = kind == MaterialKind
                    ? FromMaterials(identity, asset.MaterialOverrides) ?? FromMaterials(identity, asset.AutoResolvedMaterials)
                    : FromRenderAssets(kind, identity, asset.ResourceOverrides) ?? FromRenderAssets(kind, identity, asset.AutoResolvedAssets);
                if (found) return found;
            }
            foreach (var other in Resources.FindObjectsOfTypeAll<LiberaFxUnityBindingAsset>())
            {
                if (other == bindings) continue;
                found = FromBindings(kind, identity, other);
                if (found) return found;
            }
#if UNITY_EDITOR
            found = LiberaFxEngineAssetIdentity.LoadInEditor(identity, out _);
            if (found is GameObject prefab && kind == ModelKind)
                found = prefab.GetComponentInChildren<MeshFilter>()?.sharedMesh;
            if (found && Matches(kind, found)) return found;
#endif
            return null;
        }

        private static Object FromBindings(uint kind, string identity, LiberaFxUnityBindingAsset bindings)
        {
            if (!bindings) return null;
            return kind == MaterialKind ? FromMaterials(identity, bindings.Materials) : FromRenderAssets(kind, identity, bindings.RenderAssets);
        }

        private static Object FromRenderAssets(uint kind, string identity, LiberaFxUnityRenderAssetBinding[] items)
        {
            foreach (var item in items ?? Array.Empty<LiberaFxUnityRenderAssetBinding>())
            {
                if (item == null || item.assetIdentity != identity) continue;
                if (kind == ModelKind && item.mesh) return item.mesh;
                if (kind == TextureKind && item.texture) return item.texture;
            }
            return null;
        }

        private static Object FromMaterials(string identity, LiberaFxUnityMaterialBinding[] items)
        {
            foreach (var item in items ?? Array.Empty<LiberaFxUnityMaterialBinding>())
                if (item != null && item.assetIdentity == identity && item.material) return item.material;
            return null;
        }

        private static bool Matches(uint kind, Object value) =>
            kind == ModelKind ? value is Mesh : kind == TextureKind ? value is Texture : value is Material;


        /// <summary>
        /// The engine assets a played override names that the effect's own bindings do not resolve (it may reference
        /// assets the asset's import never saw), resolved by <see cref="Resolve"/>.
        /// </summary>
        internal static void AddMissingBindings(LiberaFxUnityBindingLookup lookup, byte[] package,
            LiberaFxUnityBindingAsset bindings)
        {
            foreach (var (kind, identity) in EngineAssets(package))
            {
                if (lookup.Has(kind, identity)) continue;
                var found = Resolve(kind, identity, bindings);
                if (found) lookup.AddResolved(kind, identity, found);
            }
        }

        /// <summary>Every engine asset the package names, in every scope and renderer (LIBERA_ENGINE_ASSET_* kind and identity).</summary>
        internal static IEnumerable<(uint Kind, string Identity)> EngineAssets(byte[] package)
        {
            if (libera_package_engine_asset_count(package, (ulong)package.LongLength, out var count) != NativeResult.Ok) yield break;
            var buffer = new byte[512];
            for (var index = 0u; index < count; ++index)
            {
                var result = libera_package_engine_asset(package, (ulong)package.LongLength, index, out var kind, buffer,
                    (ulong)buffer.Length, out var bytes);
                if (result == NativeResult.InsufficientWork)
                {
                    buffer = new byte[checked((int)bytes)];
                    result = libera_package_engine_asset(package, (ulong)package.LongLength, index, out kind, buffer,
                        (ulong)buffer.Length, out bytes);
                }
                if (result == NativeResult.Ok) yield return (kind, Encoding.UTF8.GetString(buffer, 0, (int)bytes));
            }
        }

#if UNITY_EDITOR || DEVELOPMENT_BUILD
        private sealed class PlayedEntry { public ulong Revision; public byte[] Bytes; }
        private static readonly ConditionalWeakTable<byte[], PlayedEntry> Played = new ConditionalWeakTable<byte[], PlayedEntry>();

        private static byte[] CopyForPackage(byte[] assetBytes)
        {
            var result = libera_asset_override_copy_for_package(assetBytes, (ulong)assetBytes.LongLength, null, 0, out var size);
            while (result == NativeResult.InsufficientWork)
            {
                var copy = new byte[checked((long)size)];
                result = libera_asset_override_copy_for_package(assetBytes, (ulong)assetBytes.LongLength, copy,
                    (ulong)copy.LongLength, out size);
                if (result == NativeResult.Ok && size == (ulong)copy.LongLength) return copy;
                // A transfer replaced the override between the two calls: InsufficientWork again with the new size.
            }
            if (result == NativeResult.Ok && size == 0) return null;
            // NodeNotFound: no override for this asset. InvalidBinary: not a package; the host reports that itself.
            if (result != NativeResult.NodeNotFound && result != NativeResult.Ok && result != NativeResult.InvalidBinary)
                Debug.LogWarning("LIBERA FX: asset override lookup failed (" + result + "); playing the asset's own package.");
            return null;
        }

        // The "override active" marker: an on-screen line while any transferred package is in force, and a log line
        // on every change. It outlives scenes and Live Game endpoints, as the overrides do.
        internal static void StartMarker()
        {
            if (!Application.isPlaying || Marker.Instance) return;
            var owner = new GameObject("LIBERA FX Asset Override Marker") { hideFlags = HideFlags.HideAndDontSave };
            Object.DontDestroyOnLoad(owner);
            owner.AddComponent<Marker>();
        }

        internal sealed class Marker : MonoBehaviour
        {
            internal static Marker Instance;
            private ulong revision;
            private int count;
            private float next;
            private GUIStyle style;
            private void Awake() => Instance = this;
            private void OnDestroy() { if (Instance == this) Instance = null; }
            private void Update()
            {
                if (Time.unscaledTime < next) return;
                next = Time.unscaledTime + 0.5f;
                Refresh();
            }
            // Reads the registry; logs once per revision change. Returns the active override count.
            internal int Refresh()
            {
                count = Count(out var current);
                if (current == revision) return count;
                revision = current;
                var names = string.Join(", ", Labels());
                Debug.Log("LIBERA FX: " + count + " transferred asset override(s) active" + (names.Length == 0 ? "" : ": " + names));
                return count;
            }
            private void OnGUI()
            {
                if (count == 0) return;
                style ??= new GUIStyle(GUI.skin.label) { fontStyle = FontStyle.Bold, normal = { textColor = new Color(1f, 0.55f, 0f) } };
                GUI.Label(new Rect(8, 8, 640, 24),
                    "LIBERA FX: " + count + " transferred asset override(s) active (development build)", style);
            }
        }
#else
        internal static void StartMarker() { }
#endif

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private unsafe struct NativeInfo
        {
            public uint StructSize, Reserved;
            public fixed byte AssetId[16]; // big-endian GUID bytes
            public ulong ByteCount, Revision;
        }

#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_asset_override_count(out uint count, out ulong revision);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_asset_override_copy_for_package([In] byte[] package, ulong packageByteCount,
            [Out] byte[] destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_asset_override_info(uint index, ref NativeInfo info, [Out] byte[] label,
            ulong labelCapacity, out ulong labelBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_package_engine_asset_count([In] byte[] package, ulong byteCount, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_package_engine_asset([In] byte[] package, ulong byteCount, uint index,
            out uint kind, [Out] byte[] path, ulong capacity, out ulong pathBytes);
        // For tools and tests that stamp packages (16 identity bytes, big-endian GUID; all zero removes it).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_package_with_asset_id([In] byte[] package, ulong byteCount,
            [In] byte[] assetId, [Out] byte[] destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_asset_override_revoke_all(out uint removed);
    }
}
#endif
