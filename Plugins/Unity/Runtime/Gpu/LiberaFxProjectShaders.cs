using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #327 (docs/design/shared-contracts.md 8.7): the project's own GPU particle interpreter, which is the shipped one and the shader
    /// functions of the project's node packs. LiberaFxConverter writes it into a Resources folder of the project: a compute shader, the same
    /// shader for Direct3D 12 and the list of the operators. One for the project: every effect uses it. When it cannot be used, that is reported once, the shipped one
    /// runs, and effects with the project's functions are refused by pack name. Main thread only.
    /// </summary>
    internal static class LiberaFxProjectShaders
    {
        [Serializable] sealed class List { public string shipped = "", table = ""; }
        [Serializable] sealed class Manifest { public Entry[] shaders = Array.Empty<Entry>(); }
        [Serializable] sealed class Entry { public string module = "", textHash = ""; }

        const string ListName = "LiberaProjectInterpreter", Again = " Run LiberaFxConverter shaders --project again.";
        static readonly HashSet<string> noted = new HashSet<string>(StringComparer.Ordinal); // packs
        static bool read;
        static string current;
        static ComputeShader simulation; // the found one, until Reset: a start of an effect does not look for it again
        static ComputeShader instance; // a copy of it for the executor of the lists
        static string problem = ""; // why the project's shaders are not used

        /// <summary>
        /// The table of the project's interpreter, a hash of its functions and instruction numbers; null: the shipped one runs. The shader
        /// has a kernel LiberaTable_&lt;table&gt;, so that files of two converter runs do not mix. Read before the first package, so that Core knows
        /// its operators.
        /// </summary>
        internal static string Current
        {
            get
            {
                if (read) return current;
                read = true;
                // Core outlives a reload of the scripts, so an old list goes even when there is no new one.
                NativeGpuPayload.SetProjectOperators(null);
                var list = Resources.Load<TextAsset>(ListName);
                if (list) current = Read(list);
                return current;
            }
        }

        static string Read(TextAsset asset)
        {
            var list = new List();
            try { JsonUtility.FromJsonOverwrite(asset.text, list); }
            catch (ArgumentException) { } // reported below as made for another version
            if (string.IsNullOrEmpty(list.table) || list.shipped != ShippedHash())
            {
                Report(ListName + " was made for another version of this package." + Again);
                return null;
            }
            var error = NativeGpuPayload.SetProjectOperators(asset.bytes);
            if (error == null) return list.table;
            Report(ListName + ": " + error + ".");
            return null;
        }

        // The text of this package's shader (ProjectShaderCommand.cs): other bindings or packet fields would draw nonsense without an error.
        static string ShippedHash()
        {
            var manifest = new Manifest();
            var asset = Resources.Load<TextAsset>("LiberaShaders.manifest");
            if (asset) JsonUtility.FromJsonOverwrite(asset.text, manifest);
            return Array.Find(manifest.shaders, entry => entry.module == "gpu-particle")?.textHash;
        }

        internal const string ShaderName = "LiberaProjectGpuParticle", Direct3D12Name = ShaderName + Direct3D12;
        internal const string ShippedName = "LiberaGpuParticle";
        const string Direct3D12 = "D3D12";

        /// <summary>
        /// The file for a graphics API, of the project's shader or the shipped one. The one for Direct3D 12 is compiled with DXC, in seconds instead of
        /// minutes (#327, #577). Decided by the API: on Direct3D 11 that shader says that it is supported, and does nothing.
        /// </summary>
        internal static string NameFor(GraphicsDeviceType api, string name = ShaderName) => api == GraphicsDeviceType.Direct3D12 ? name + Direct3D12 : name;

        /// <summary>The shipped particle simulation for this graphics API.</summary>
        internal static ComputeShader Shipped() => Resources.Load<ComputeShader>(NameFor(SystemInfo.graphicsDeviceType, ShippedName));

        /// <summary>The particle simulation: the project's, or the shipped one. Null: missing from Resources.</summary>
        internal static ComputeShader Simulation()
        {
            if (simulation) return simulation;
            if (Current != null)
            {
                var name = NameFor(SystemInfo.graphicsDeviceType);
                var own = Resources.Load<ComputeShader>(name);
                if (!own && name == Direct3D12Name && (own = Resources.Load<ComputeShader>(ShaderName)))
                {
                    // Written before Direct3D 12 had a file of its own. The first file works there as well; only its compiler is slow.
                    Debug.LogWarning("LIBERA FX: " + name + " is missing, so Direct3D 12 uses " + ShaderName + ", which Unity compiles for minutes." + Again);
                    name = ShaderName;
                }
                if (own) LiberaComputeClone.Compile(own);
                // A kernel that does not compile is missing, or not supported once it was asked for.
                var found = !own ? name + " is missing." + Again
                    : !own.HasKernel("Simulate") || !own.IsSupported(own.FindKernel("Simulate")) ? CompilerMessage(own) ?? name + " does not compile, or not for this GPU."
                    : !own.HasKernel("LiberaTable_" + current) ? name + " and " + ListName + " are of different runs of the converter." + Again : null;
                if (found == null) return simulation = own;
                current = null;
                NativeGpuPayload.SetProjectOperators(null);
                Report(found);
            }
            var shipped = Shipped();
            return simulation = shipped && shipped.HasKernel("Simulate") ? shipped : null;
        }

        /// <summary>
        /// The copy of the simulation that all effects run (LiberaGpuModules.Particle). After Reset the next effect gets a new one. Those that play keep
        /// theirs, whose instruction numbers are the ones in their programs: an import changes the file's own shader in place.
        /// </summary>
        internal static ComputeShader SimulationInstance()
        {
            if (instance) return instance;
            var source = Simulation();
            return source ? instance = LiberaComputeClone.Of(source) : null;
        }

        /// <summary>
        /// Throws when a program with the project's functions cannot run: its shader does not work (which is only known when it is
        /// loaded), or it was read with another interpreter than the one that would run it now.
        /// </summary>
        internal static void Require(LiberaGpuProgram program)
        {
            if (program.interpreter == null) return;
            var usable = Simulation();
            if (usable && program.interpreter == Current) return;
            var packs = string.Join(", ", program.nodePacks.Select(pack => "'" + pack.Id + "' " + pack.ExportedVersion));
            throw new InvalidOperationException(Current == null
                ? "GPU node pack " + packs + " is not in this game's shaders: " + problem
                : "The project's shader functions have changed since this effect was started (GPU node pack " + packs + "). Play it again.");
        }

        /// <summary>Logs, once for each pack in a run, that an effect runs functions that changed since its export. It plays all the same.</summary>
        internal static void Note(LiberaFxNodePackUse pack, UnityEngine.Object effect)
        {
            if (pack.Changed && noted.Add(pack.Id)) Debug.Log("LIBERA FX: " + pack.notice, effect);
        }

        /// <summary>A run starts, or the editor imported the project's files again: packages played from now on use the files as they are.</summary>
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        internal static void Reset()
        {
            read = false;
            noted.Clear();
            current = null;
            simulation = instance = null;
            problem = "";
        }

        static void Report(string found)
        {
            problem = found;
            Debug.LogError("LIBERA FX: " + found + " Effects without the project's shader functions still play.");
        }

        static string CompilerMessage(ComputeShader shader)
        {
#if UNITY_EDITOR
            foreach (var message in UnityEditor.ShaderUtil.GetComputeShaderMessages(shader))
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    return message.file + ", line " + message.line + ": " + message.message + ".";
#endif
            return null;
        }
    }
}
