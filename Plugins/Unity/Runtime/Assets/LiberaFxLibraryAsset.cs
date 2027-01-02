using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #215/#244 (docs/design/shared-libraries.md §5.3): a soft Point Set library (an imported .lfxpts file: one Point Set
    /// Output of a library). While the asset is loaded its content is registered with LIBERA FX. A spawnable asset binds one
    /// per soft library slot (<see cref="LiberaFxEffectAsset.SoftLibraries"/>, lazy references, set in the .lfxp
    /// importer or by a .lfxbundle import); any library with the slot's output name and point kind fits. Play loads any
    /// that are not loaded yet, or the game loads them its own way first (Addressables, an AssetBundle, Resources.LoadAsync).
    /// </summary>
    public sealed class LiberaFxLibraryAsset : ScriptableObject
    {
        [SerializeField] private byte[] libraryBytes = Array.Empty<byte>();
        [SerializeField] private string libraryId = "";
        [SerializeField] private string libraryName = "";
        [SerializeField] private long libraryRevision;
        [SerializeField] private string libraryOutput = "";
        [SerializeField] private int pointKind;
        [NonSerialized] private byte[] key;

        public Guid LibraryId => Guid.TryParse(libraryId, out var id) ? id : Guid.Empty;
        public string LibraryName => libraryName;
        public long LibraryRevision => libraryRevision;
        /// <summary>#244: the Point Set Output the file holds; a slot of the same output name and point kind accepts it.</summary>
        public string LibraryOutput => libraryOutput;
        /// <summary>1: points, 2: a curve.</summary>
        public int PointKind => pointKind;
        public byte[] LibraryBytes => libraryBytes;
        public bool IsRegistered => key != null;
        internal byte[] ContentKey => key; // another array for other content

        /// <summary>Validates and stores a .lfxpts file, and registers it in place of the previous content.</summary>
        public bool SetLibraryBytes(byte[] bytes)
        {
            if (!LiberaFxPackage.ReadLibrary(bytes, out var id, out var name, out var revision, out var output, out var kind)) return false;
            Unregister();
            libraryBytes = (byte[])bytes.Clone();
            libraryId = id.ToString("D");
            libraryName = name;
            libraryRevision = revision;
            libraryOutput = output;
            pointKind = kind;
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
