using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // In the editor a package's parameter names are checked against the shader files the materials include, so a project that
    // did not write its files again after a change is told which name is missing. A build has only the package's channels,
    // which never change (append only).
    internal static class LiberaFxMaterialParameterFiles
    {
        private static readonly Dictionary<string, (string path, long written, Dictionary<string, int> channels)> lists =
            new Dictionary<string, (string, long, Dictionary<string, int>)>(StringComparer.Ordinal);

        internal static void Require(string fullName, int channel)
        {
            if (string.IsNullOrEmpty(fullName)) return; // a gap between two parameters
            var cut = fullName.IndexOf(".params/", StringComparison.Ordinal);
            if (cut <= 0) throw new InvalidOperationException("Material parameter '" + fullName + "' is not an '<owner>.params/<name>'.");
            var owner = fullName.Substring(0, cut);
            var name = fullName.Substring(cut + 8);
            var channels = Channels(owner, out var path);
            var remedy = " Write the project's shader files again: LiberaFxConverter parameters --project <project.lfxsettings> --plugin unity --outdir Assets/LiberaFxProject/Params.";
            if (channels == null)
                throw new InvalidOperationException("Material parameter '" + fullName + "': the project has no " + owner + ".hlsl with its parameters." + remedy);
            if (!channels.TryGetValue(name, out var found))
                throw new InvalidOperationException("Material parameter '" + fullName + "' is not in " + path + "." + remedy);
            if (found != channel)
                throw new InvalidOperationException("Material parameter '" + fullName + "' has channel " + channel + " in the effect and " + found +
                    " in " + path + "." + remedy);
        }

        private static readonly Dictionary<(Shader shader, string part), bool> included = new Dictionary<(Shader, string), bool>();
        internal const string ParameterReader = "LIBERA_PARAMETER_READER", ModelSpace = "LIBERA_MODEL_SPACE_INCLUDED";

        /// <summary>Whether the shader's source files include the file with this include guard (or use its sub graph).</summary>
        internal static bool IncludedBy(Shader shader, string part)
        {
            if (!shader) return false;
            if (included.TryGetValue((shader, part), out var known)) return known;
            var path = UnityEditor.AssetDatabase.GetAssetPath(shader);
            var result = false;
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            // A Shader Graph's dependencies name its sub graphs' files; a text shader's do not name its includes.
            foreach (var file in string.IsNullOrEmpty(path) ? Array.Empty<string>() : UnityEditor.AssetDatabase.GetDependencies(path, true))
                if (file.EndsWith(".shader", StringComparison.OrdinalIgnoreCase) || file.EndsWith(".hlsl", StringComparison.OrdinalIgnoreCase))
                    result = result || Includes(file, part, seen);
            return included[(shader, part)] = result;
        }

        private static bool Includes(string file, string part, HashSet<string> seen)
        {
            var full = System.IO.Path.GetFullPath(file);
            if (file.StartsWith("Packages/com.unity.", StringComparison.Ordinal) || !seen.Add(full) || !System.IO.File.Exists(full)) return false;
            foreach (var line in System.IO.File.ReadAllLines(full))
            {
                if (line.IndexOf(part, StringComparison.Ordinal) >= 0) return true;
                var text = line.TrimStart();
                if (!text.StartsWith("#include", StringComparison.Ordinal)) continue;
                var parts = text.Split('"');
                if (parts.Length < 3) continue;
                if (Includes(parts[1], part, seen) || Includes(System.IO.Path.Combine(System.IO.Path.GetDirectoryName(full), parts[1]), part, seen)) return true;
            }
            return false;
        }

        private static Dictionary<string, int> Channels(string owner, out string path)
        {
            if (lists.TryGetValue(owner, out var known) && System.IO.File.Exists(known.path) &&
                System.IO.File.GetLastWriteTimeUtc(known.path).Ticks == known.written)
            {
                path = known.path;
                return known.channels;
            }
            lists.Remove(owner);
            var file = owner == "libera" ? "Parameters" : owner;
            foreach (var guid in UnityEditor.AssetDatabase.FindAssets(file))
            {
                path = UnityEditor.AssetDatabase.GUIDToAssetPath(guid);
                if (!string.Equals(System.IO.Path.GetFileName(path), file + ".hlsl", StringComparison.Ordinal)) continue;
                var full = System.IO.Path.GetFullPath(path);
                var written = System.IO.File.GetLastWriteTimeUtc(full).Ticks;
                var channels = new Dictionary<string, int>(StringComparer.Ordinal);
                var prefix = "#define LIBERA_CHANNEL_" + owner + "_";
                foreach (var line in System.IO.File.ReadAllLines(full))
                {
                    if (!line.StartsWith(prefix, StringComparison.Ordinal)) continue;
                    var parts = line.Substring(prefix.Length).Split(' ');
                    if (parts.Length == 2 && int.TryParse(parts[1], out var channel)) channels[parts[0]] = channel;
                }
                if (channels.Count == 0) continue;
                path = full;
                lists[owner] = (full, written, channels);
                return channels;
            }
            path = null;
            return null;
        }
    }
}
