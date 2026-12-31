using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #327 (docs/design/shared-contracts.md 8.7 and 8.8): an operator that is a shader function of the project runs in Unity; Godot's
    /// project_shader_smoke with the same packages.
    /// - Without the project's interpreter a package with the operator is refused and names the node pack.
    /// - A function that does not compile is reported once with its file and line and stops only the effects that use it.
    /// - With the interpreter the function gives the values of the built-in Smoothstep, which computes the same curve, and an effect
    ///   without the operator gives the same particles as on the shipped one, bit for bit.
    /// - A later version of the pack: one log line and the statistics say so. Files of another version of the package are not used.
    /// - Direct3D 12 has a file of its own, compiled with DXC. RunDirect3D12 does all of the above on it, so the comparison with the shipped shader is one
    ///   between the two compilers. Direct3D 11 and Vulkan keep the other file, and a player gets only what its graphics APIs load.
    /// On Direct3D 11 Unity compiles the project's particle shader once, which takes minutes. Set LIBERAFX_UNITY_PROJECT_SHADER_FIXTURES to
    /// the folder of LiberaFx.Tests --project-shader-fixtures after regen-fixtures.py. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaProjectShaderVerification
    {
        const string AssetFolder = "Assets/LiberaProjectShaderTest", Shaders = AssetFolder + "/Resources", List = Shaders + "/LiberaProjectShaders.bytes";
        const string Pack = "studio.nodes.fx";

        static string directory;
        static readonly List<string> log = new List<string>();

        public static void Run() => Run(GraphicsDeviceType.Direct3D11);

        /// <summary>Needs an editor with -force-d3d12.</summary>
        public static void RunDirect3D12() => Run(GraphicsDeviceType.Direct3D12);

        static void Run(GraphicsDeviceType api)
        {
            Exception failure = null;
            var report = "";
            Application.logMessageReceived += OnLog;
            try { report = Verify(api); }
            catch (Exception error) { failure = error; }
            finally
            {
                Application.logMessageReceived -= OnLog;
                AssetDatabase.DeleteAsset(AssetFolder);
                LiberaFxProjectShaders.Reset();
            }
            if (failure != null) Debug.LogError("Project shader FAILED: " + failure);
            else Debug.Log(report + "PASS on " + api + ": a shader function of the project gives the built-in values in Unity; what cannot run is refused by name");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void OnLog(string message, string stack, LogType type) => log.Add(message);

        static string Verify(GraphicsDeviceType api)
        {
            // Elsewhere than on Windows, Run is for the API that the editor has.
            Require(SystemInfo.graphicsDeviceType == api || api == GraphicsDeviceType.Direct3D11 && Application.platform != RuntimePlatform.WindowsEditor,
                $"The editor runs on {SystemInfo.graphicsDeviceType}, not on {api}.");
            Files();
            directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_PROJECT_SHADER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_UNITY_PROJECT_SHADER_FIXTURES.");
            Require(!Directory.Exists(AssetFolder), AssetFolder + " already exists; it is not overwritten.");
            LiberaFxProjectShaders.Reset();
            Refused("own.lfxp", "'" + Pack + "' 1.0.0 is not in this game's shaders", "LiberaFxConverter shaders --project");
            var shipped = Particles("plain.lfxp", out var packs);
            Require(packs.Count == 0, "No pack in the statistics of an effect without the operator.");

            Import("broken");
            log.Clear();
            Refused("broken.lfxp", "'" + Pack + "' 1.0.0 is not in this game's shaders", Pack + "/shaders/step.lsl, line 4", "missing");
            Same(shipped, Particles("plain.lfxp", out _), "Other effects still play on the shipped shaders");
            Refused("broken.lfxp", Pack, "not in this game's shaders");
            Require(Told("step.lsl, line 4") == 1, "One error for the function that does not compile: " + string.Join("\n", log));

            Import("good");
            var own = Particles("own.lfxp", out packs);
            Require(packs.Count == 1 && packs[0].Id == Pack && packs[0].ExportedVersion == "1.0.0" && packs[0].Version == "1.0.0" && !packs[0].Changed,
                "The statistics name the pack.");
            Same(shipped, Particles("plain.lfxp", out _), "An effect without the operator is the same on both interpreters");
            Require(LiberaFxProjectShaders.Simulation().name == (api == GraphicsDeviceType.Direct3D12 ? "LiberaProjectGpuParticleD3D12" : "LiberaProjectGpuParticle"),
                "The file of this graphics API runs, not " + LiberaFxProjectShaders.Simulation().name);
            int alive = 0, changing = 0;
            var worst = 0f;
            for (var index = 0; index < shipped.Length; ++index)
            {
                Require(shipped[index].Alive == own[index].Alive, "The same particles live.");
                if (!shipped[index].Alive) continue;
                ++alive;
                if (shipped[index].Color.x > 0.01f && shipped[index].Color.x < 0.99f) ++changing;
                for (var lane = 0; lane < 4; ++lane) worst = Math.Max(worst, Math.Abs(shipped[index].Color[lane] - own[index].Color[lane]));
                worst = Math.Max(worst, Math.Abs(shipped[index].Rotation - own[index].Rotation));
            }
            Require(alive > 0 && changing > 0 && worst < 1e-5f, $"The project's function gives the built-in values ({alive} particles, {changing} inside the curve, difference {worst}).");

            // The same files imported again are the same interpreter: an effect that was prepared before still plays.
            Play("own.lfxp", effect =>
            {
                Require(effect.Play() == NativeResult.Ok, "own.lfxp plays: " + effect.LastError);
                var program = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single().Program;
                AssetDatabase.ImportAsset(List, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
                LiberaFxProjectShaders.Require(program);
                Require(program.interpreter != null && LiberaFxProjectShaders.Simulation() == LiberaFxProjectShaders.Simulation(), "The project's shader is kept.");
            });

            // An export from before Direct3D 12 had a file of its own: the first file runs there, and one message says so.
            if (api == GraphicsDeviceType.Direct3D12)
            {
                var faster = Shaders + "/LiberaProjectGpuParticleD3D12.compute";
                var kept = File.ReadAllText(faster);
                log.Clear();
                AssetDatabase.DeleteAsset(faster);
                var slower = Particles("own.lfxp", out _);
                Require(LiberaFxProjectShaders.Simulation().name == "LiberaProjectGpuParticle" && Told("D3D12 is missing") == 1 && Told("shaders --project again") == 1,
                    "One message for an older export: " + string.Join("\n", log));
                for (var index = 0; index < own.Length; ++index)
                    Require(own[index].Alive == slower[index].Alive && (!own[index].Alive || (own[index].Color - slower[index].Color).magnitude < 1e-5f), "Both files give the same particles.");
                File.WriteAllText(faster, kept);
                AssetDatabase.ImportAsset(faster, ImportAssetOptions.ForceSynchronousImport);
                Require(LiberaFxProjectShaders.Simulation().name == "LiberaProjectGpuParticleD3D12", "The new file is used as soon as it is there.");
            }

            // A later version of the pack: only the list differs here, so that no shader compiles again.
            var list = File.ReadAllBytes(List);
            Write(Renamed(Renamed(list, name => name.Length == 8 && name.All(Uri.IsHexDigit) && !LiberaFxProjectShaders.Current.Equals(name), "00000001"), name => name == "1.0.0", "1.3.0"));
            log.Clear();
            Same(own, Particles("own.lfxp", out packs), "The package plays with the changed pack");
            Require(packs.Count == 1 && packs[0].ExportedVersion == "1.0.0" && packs[0].Version == "1.3.0" && packs[0].Changed, "The statistics mark the changed pack.");
            Particles("own.lfxp", out _);
            Require(Told("GPU node pack '" + Pack + "': ") == 1 && Told("this game's shaders have 1.3.0") == 1, "One log line for the changed pack: " + string.Join("\n", log));

            Write(Renamed(list, name => name == "Step", "Rise"));
            Refused("own.lfxp", "has no operator 'Step'", "exported with 1.0.0");
            Write(Renamed(list, name => name.Length == 64 && name.All(Uri.IsHexDigit), new string('0', 64)));
            log.Clear();
            Refused("own.lfxp", Pack, "not in this game's shaders");
            Require(Told("made for another version of this package") == 1, "One error for files of another version: " + string.Join("\n", log));
            return $"PROJECT_SHADER api={api} particles={alive} inside_the_curve={changing} worst_difference={worst}\n";
        }

        // Which file each graphics API loads, and that a player has it and no other.
        static void Files()
        {
            const string Slow = "LiberaProjectGpuParticle", Fast = "LiberaProjectGpuParticleD3D12";
            GraphicsDeviceType[] eleven = { GraphicsDeviceType.Direct3D11 }, twelve = { GraphicsDeviceType.Direct3D12, GraphicsDeviceType.Vulkan }, both = { eleven[0], twelve[0] };
            foreach (var api in new[] { GraphicsDeviceType.Direct3D11, GraphicsDeviceType.Vulkan, GraphicsDeviceType.Metal })
                Require(LiberaFxProjectShaders.NameFor(api) == Slow, api + " keeps its shader.");
            Require(LiberaFxProjectShaders.NameFor(GraphicsDeviceType.Direct3D12) == Fast, "Direct3D 12 has its own.");
            foreach (var (apis, slow, fast) in new[] { (eleven, true, false), (twelve, false, true), (both, true, true) })
                Require(LiberaFxProjectShaderBuild.Needed(Slow, ShaderCompilerPlatform.D3D, apis, true) == slow && LiberaFxProjectShaderBuild.Needed(Fast, ShaderCompilerPlatform.D3D, apis, true) == fast,
                    "The files of a player for " + string.Join(", ", apis));
            Require(LiberaFxProjectShaderBuild.Needed(Slow, ShaderCompilerPlatform.Vulkan, twelve, true) && !LiberaFxProjectShaderBuild.Needed(Fast, ShaderCompilerPlatform.Vulkan, twelve, true),
                "Vulkan's part of a player has the shader that Vulkan loads.");
            // The shipped pair follows the same rule.
            const string Shipped = "LiberaGpuParticle";
            foreach (var (apis, slow, fast) in new[] { (eleven, true, false), (twelve, false, true), (both, true, true) })
                Require(LiberaFxProjectShaderBuild.Needed(Shipped, ShaderCompilerPlatform.D3D, apis, true, Shipped) == slow &&
                    LiberaFxProjectShaderBuild.Needed(Shipped + "D3D12", ShaderCompilerPlatform.D3D, apis, true, Shipped) == fast, "The shipped files of a player for " + string.Join(", ", apis));
            Require(LiberaFxProjectShaders.Shipped().name == Shipped + (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D12 ? "D3D12" : ""), "The shipped file of this API runs.");
            // The one long wait says so, and only that one.
            var source = Resources.Load<ComputeShader>(Shipped);
            Require(LiberaFxEditorServices.Wait(source, GraphicsDeviceType.Direct3D11).Contains("Direct3D 11 (about") && LiberaFxEditorServices.Wait(source, GraphicsDeviceType.Direct3D12) == null
                && LiberaFxEditorServices.Wait(Resources.Load<ComputeShader>(Shipped + "D3D12"), GraphicsDeviceType.Direct3D12) == null, "The message before a long compile.");
            Require(LiberaFxProjectShaderBuild.Needed(Slow, ShaderCompilerPlatform.D3D, twelve, false), "An export without the file for Direct3D 12 keeps its shader in a player.");
        }

        // The block with another name of the same length in the place of the one that is meant. Its names stand between zeros.
        static byte[] Renamed(byte[] block, Func<string, bool> which, string to)
        {
            int at = BitConverter.ToInt32(block, 16), end = at + BitConverter.ToInt32(block, 20), found = 0;
            var changed = (byte[])block.Clone();
            for (var next = at; at < end; at = next + 1)
            {
                next = Array.IndexOf(block, (byte)0, at);
                if (!which(System.Text.Encoding.UTF8.GetString(block, at, next - at))) continue;
                Require(next - at == to.Length && ++found == 1, "One name of the same length as " + to);
                System.Text.Encoding.UTF8.GetBytes(to, 0, to.Length, changed, at);
            }
            Require(found == 1, "The list has the name that becomes " + to);
            return changed;
        }

        // What the package itself reports. Each refused start also logs its own error, which repeats the reason.
        static int Told(string part) => log.Count(line => line.StartsWith("LIBERA FX: ", StringComparison.Ordinal) && line.Contains(part));

        static void Import(string name)
        {
            Directory.CreateDirectory(Shaders);
            foreach (var file in Directory.GetFiles(Path.Combine(directory, name, "unity", "Resources")))
                File.Copy(file, Path.Combine(Shaders, Path.GetFileName(file)), true);
            // With a GUID of its own in each run Unity would compile the same text again, for minutes; it still compiles a changed one.
            foreach (var file in Directory.GetFiles(Shaders, "*.compute"))
                File.WriteAllText(file + ".meta", "fileFormatVersion: 2\nguid: 5d1c2a4093b74c0e8f1132700000000" + (file.EndsWith("D3D12.compute", StringComparison.Ordinal) ? "2" : "1") + "\n");
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
        }

        static void Write(byte[] list)
        {
            File.WriteAllBytes(List, list);
            AssetDatabase.ImportAsset(List, ImportAssetOptions.ForceSynchronousImport);
        }

        static void Same(LiberaGpuParticle[] expected, LiberaGpuParticle[] found, string message) => Require(expected.SequenceEqual(found), message);

        static void Refused(string file, params string[] parts) => Play(file, effect =>
        {
            Require(effect.Play() != NativeResult.Ok, file + " must be refused.");
            foreach (var part in parts) Require((effect.LastError ?? "").Contains(part), $"{file}: '{part}' is not in: {effect.LastError}");
        });

        // The particles after 40 steps.
        static LiberaGpuParticle[] Particles(string file, out IReadOnlyList<LiberaFxNodePackUse> packs)
        {
            LiberaGpuParticle[] particles = null;
            IReadOnlyList<LiberaFxNodePackUse> used = null;
            Play(file, effect =>
            {
                Require(effect.Play() == NativeResult.Ok, file + " plays: " + effect.LastError);
                for (var frame = 1; frame <= 40; ++frame)
                    Require(effect.AdvancePreview(frame / 60.0) == NativeResult.Ok, file + " advances: " + effect.LastError);
                used = effect.Statistics.NodePacks;
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single();
                particles = new LiberaGpuParticle[gpu.Capacity];
                gpu.ReadbackForDiagnostics(particles);
            });
            packs = used;
            return particles;
        }

        static void Play(string file, Action<LiberaFxEffect> check)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject("Project shader " + file);
            try
            {
                var bytes = File.ReadAllBytes(Path.Combine(directory, file));
                bytes[28] = 0; // root GPU particles need a manually ended root, as in Tests/Engines/spawn_timing.py
                // The binding that an import writes for the effect's GPU particle. Its id is new in each fixture, which has it in a file.
                var particle = File.ReadAllText(Path.Combine(directory, Path.ChangeExtension(file, ".node.txt"))).Trim();
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = particle, sizeScale = 1 } });
                asset.SetPackageBytes(bytes);
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
                check(effect);
            }
            finally
            {
                // Edit Mode does not call it: the effect gives its GPU systems back, as in LiberaGpuPoolVerification.
                var played = owner.GetComponent<LiberaFxEffect>();
                if (played) typeof(LiberaFxEffect).GetMethod("OnDestroy", BindingFlags.NonPublic | BindingFlags.Instance).Invoke(played, null);
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
