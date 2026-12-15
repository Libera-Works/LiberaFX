using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #215 (docs/design/shared-libraries.md §5.3): a soft Point Set library (an imported .lfxlib file). While the asset is
    /// loaded its content is registered with LIBERA FX, so effects that read it softly can start. A spawnable asset names
    /// its soft libraries (<see cref="LiberaFxSpawnableAsset.SoftLibraries"/>, lazy references); Play loads any that are not
    /// loaded yet, or the game loads them its own way first (Addressables, an AssetBundle, Resources.LoadAsync).
    /// </summary>
    public sealed class LiberaFxLibraryAsset : ScriptableObject
    {
        [SerializeField] private byte[] libraryBytes = Array.Empty<byte>();
        [SerializeField] private string libraryId = "";
        [SerializeField] private string libraryName = "";
        [SerializeField] private long libraryRevision;
        [NonSerialized] private byte[] key;

        public Guid LibraryId => Guid.TryParse(libraryId, out var id) ? id : Guid.Empty;
        public string LibraryName => libraryName;
        public long LibraryRevision => libraryRevision;
        public bool IsRegistered => key != null;

        /// <summary>Validates and stores a .lfxlib file, and registers it in place of the previous content.</summary>
        public bool SetLibraryBytes(byte[] bytes)
        {
            if (!LiberaFxPackage.ReadLibrary(bytes, out var id, out var name, out var revision)) return false;
            Unregister();
            libraryBytes = (byte[])bytes.Clone();
            libraryId = id.ToString("D");
            libraryName = name;
            libraryRevision = revision;
            Register();
            return key != null;
        }

        private void OnEnable() => Register();
        private void OnDisable() => Unregister();

        private void Register()
        {
            if (key != null || libraryBytes == null || libraryBytes.Length == 0) return;
            key = LiberaFxPackage.RegisterLibrary(libraryBytes);
        }

        private void Unregister()
        {
            if (key == null) return;
            LiberaFxPackage.UnregisterLibrary(key);
            key = null;
        }
    }
}
