using System;
using System.Collections.Generic;
using System.IO;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #244 (docs/design/shared-libraries.md §5.4): the project's library folder for .lfxbundle imports
    /// (Project Settings > LIBERA FX Libraries; stored in ProjectSettings/LiberaFxLibraries.json so the team shares it).
    /// Empty: a bundle's libraries go to the bundle's folder.
    /// </summary>
    [FilePath("ProjectSettings/LiberaFxLibraries.json", FilePathAttribute.Location.ProjectFolder)]
    public sealed class LiberaFxLibrarySettings : ScriptableSingleton<LiberaFxLibrarySettings>
    {
        [SerializeField] private string libraryFolder = "";

        /// <summary>An Assets/ folder (for example Assets/Libera/Core), or empty.</summary>
        public string LibraryFolder
        {
            get => libraryFolder;
            set { libraryFolder = (value ?? "").Replace('\\', '/').TrimEnd('/'); Save(true); }
        }

        [SettingsProvider]
        private static SettingsProvider Provider() => new SettingsProvider("Project/LIBERA FX Libraries", SettingsScope.Project)
        {
            guiHandler = _ =>
            {
                var folder = EditorGUILayout.TextField(new GUIContent("Library Folder",
                    "Where an imported .lfxbundle writes its Point Set libraries (<Library>.<Output>.<id>.lfxpts). Empty: the bundle's folder."),
                    instance.LibraryFolder);
                if (folder != instance.LibraryFolder) instance.LibraryFolder = folder;
            }
        };
    }

    /// <summary>
    /// #244: imports a .lfxbundle (one effect and the .lfxpts files it uses). The effect is written beside the bundle as
    /// &lt;bundle&gt;.lfxp (the drop folder); each library is written once to the project's library folder as
    /// &lt;Library&gt;.&lt;Output&gt;.&lt;id&gt;.lfxpts, reused when that one file already holds the same library at the same or a newer
    /// revision, updated when the bundle's is newer. The effect's import settings then bind each slot to its library.
    /// Nothing is searched: the bundle says which file is which slot.
    /// </summary>
    public sealed class LiberaFxBundlePostprocessor : AssetPostprocessor
    {
        private static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            foreach (var path in imported)
                if (path.EndsWith(".lfxbundle", StringComparison.OrdinalIgnoreCase)) Import(path);
        }

        /// <summary>Extracts and binds one bundle; returns the effect's .lfxp path, or null when the bundle is not valid.</summary>
        public static string Import(string bundlePath, string libraryFolder = null)
        {
            var files = LiberaFxPackage.ReadBundle(File.ReadAllBytes(bundlePath));
            if (files == null)
            {
                Debug.LogError($"LIBERA FX: {bundlePath} is not a valid .lfxbundle.");
                return null;
            }
            var folder = string.IsNullOrEmpty(libraryFolder) ? LiberaFxLibrarySettings.instance.LibraryFolder : libraryFolder;
            if (string.IsNullOrEmpty(folder) || !folder.StartsWith("Assets", StringComparison.Ordinal))
                folder = Path.GetDirectoryName(bundlePath)!.Replace('\\', '/');
            Directory.CreateDirectory(folder);
            var effectPath = Path.ChangeExtension(bundlePath, ".lfxp").Replace('\\', '/');
            var libraries = new Dictionary<int, string>();
            AssetDatabase.StartAssetEditing();
            try
            {
                WriteIfChanged(effectPath, files[0].Bytes);
                foreach (var file in files)
                {
                    if (file.Kind != 2) continue;
                    if (!LiberaFxPackage.ReadLibrary(file.Bytes, out var id, out var name, out var revision))
                    {
                        Debug.LogError($"LIBERA FX: {bundlePath}: {file.Name} is not a valid .lfxpts library.");
                        continue;
                    }
                    var path = folder + "/" + file.Name;
                    // Only this one file is checked.
                    if (File.Exists(path) && LiberaFxPackage.ReadLibrary(File.ReadAllBytes(path), out var existingId, out _, out var existingRevision))
                    {
                        if (existingId != id)
                        {
                            Debug.LogError($"LIBERA FX: {bundlePath}: {path} holds another library ({existingId:D}); '{name}' ({id:D}) is not imported.");
                            continue;
                        }
                        if (existingRevision < revision)
                        {
                            File.WriteAllBytes(path, file.Bytes);
                            Debug.Log($"LIBERA FX: updated the library '{name}' ({id:D}) at {path} to revision {revision}.");
                        }
                    }
                    else
                    {
                        File.WriteAllBytes(path, file.Bytes);
                        Debug.Log($"LIBERA FX: wrote the library '{name}' ({id:D}) at {path}.");
                    }
                    libraries[file.Slot] = path;
                }
            }
            finally
            {
                AssetDatabase.StopAssetEditing();
            }
            foreach (var path in libraries.Values) AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            AssetDatabase.ImportAsset(effectPath, ImportAssetOptions.ForceSynchronousImport);
            foreach (var slot in libraries)
            {
                // A reimport makes a new importer object: fetch it for each slot.
                if (!(AssetImporter.GetAtPath(effectPath) is LiberaFxSpawnableImporter importer)) break;
                var library = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(slot.Value);
                if (library == null || importer.SoftLibraries.Length > slot.Key && importer.SoftLibraries[slot.Key] == library) continue;
                if (!importer.SetSoftLibrary(slot.Key, library, out var error)) Debug.LogError($"LIBERA FX: {bundlePath}: {error}");
            }
            return effectPath;
        }

        private static void WriteIfChanged(string path, byte[] bytes)
        {
            if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(bytes)) return;
            File.WriteAllBytes(path, bytes);
        }
    }
}
