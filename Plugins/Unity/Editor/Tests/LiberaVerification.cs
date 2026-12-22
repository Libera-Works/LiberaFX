using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// How a verification ends, and several of them in one Editor (docs/design/unity-shared-editor.md).
    /// A verification calls End(code) as its last act instead of EditorApplication.Exit. Started alone, the Editor exits with
    /// that code. In a group, the code is written down and the next one runs in the same Editor, so that one that leaves
    /// something behind can make a later one fail.
    /// run-unity-verifications.py starts RunGroup for the entries marked "group" in verifications.json. LIBERAFX_VERIFICATION_GROUP
    /// names a JSON file with the members in their order, with their variables, and the file that gets one line per member.
    /// </summary>
    public static class LiberaVerification
    {
        [Serializable] sealed class Variable { public string name; public string value; }
        [Serializable] sealed class Member
        {
            public string method;
            public bool quit;              // returns without End when it passed
            public string logs;            // the text files it wrote are copied to <logs><file name>
            public string[] folders;       // where it writes them
            public Variable[] variables;
        }
        [Serializable] sealed class Group { public string report; public Member[] members; }
        [Serializable] sealed class Outcome { public string method; public int code; public string why; public double seconds; public string[] reports; }

        static bool inGroup;
        static int? ended;

        public static void End(int code)
        {
            if (!inGroup) EditorApplication.Exit(code);
            else ended ??= code;   // the first one counts, as the Editor would have exited there
        }

        public static void RunGroup()
        {
            var file = Environment.GetEnvironmentVariable("LIBERAFX_VERIFICATION_GROUP");
            var code = 1;
            try
            {
                var group = JsonUtility.FromJson<Group>(File.ReadAllText(file));
                inGroup = true;
                foreach (var member in group.members)
                {
                    // Python cuts the log at these lines; one member's part goes from its begin to the next begin.
                    Debug.LogFormat(LogType.Log, LogOption.NoStacktrace, null, "LIBERA-VERIFICATION begin {0}", member.method);
                    File.AppendAllText(group.report, JsonUtility.ToJson(new Outcome { method = member.method, why = "begin" }) + "\n");
                    var outcome = Run(member);
                    Debug.LogFormat(LogType.Log, LogOption.NoStacktrace, null, "LIBERA-VERIFICATION end {0}: {1} {2}", member.method, outcome.code, outcome.why);
                    File.AppendAllText(group.report, JsonUtility.ToJson(outcome) + "\n");
                }
                code = 0;   // the results are in the report
            }
            catch (Exception error) { Debug.LogException(error); }
            finally { inGroup = false; }
            EditorApplication.Exit(code);
        }

        static Outcome Run(Member member)
        {
            var outcome = new Outcome { method = member.method, code = 1, why = "" };
            var before = member.variables.ToDictionary(variable => variable.name, variable => Environment.GetEnvironmentVariable(variable.name));
            var files = TextFiles(member);
            var settings = Settings.Select(setting => setting.Read()).ToArray();
            var started = EditorApplication.timeSinceStartup;
            ended = null;
            try
            {
                foreach (var variable in member.variables) Environment.SetEnvironmentVariable(variable.name, variable.value);
                // An Editor starts with an empty scene. What a member leaves in statics, assets or native state is for the others to find.
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var dot = member.method.LastIndexOf('.');
                var type = AppDomain.CurrentDomain.GetAssemblies().Select(assembly => assembly.GetType(member.method.Substring(0, dot))).First(found => found != null);
                var method = type.GetMethod(member.method.Substring(dot + 1), BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic, null, Type.EmptyTypes, null);
                if (method == null) throw new MissingMethodException(member.method);
                method.Invoke(null, null);
                if (ended == null && !member.quit) outcome.why = "returned without LiberaVerification.End";
                else outcome.code = ended ?? 0;
            }
            catch (Exception error)
            {
                Debug.LogException(error is TargetInvocationException { InnerException: { } inner } ? inner : error);
                outcome.code = ended is > 0 ? ended.Value : 1;
            }
            finally
            {
                foreach (var pair in before) Environment.SetEnvironmentVariable(pair.Key, pair.Value);
            }
            outcome.seconds = EditorApplication.timeSinceStartup - started;
            // A setting of the whole Editor that a member leaves changed is its own fault, whoever comes next. It is put back, so that the
            // others are not red for it too.
            for (var index = 0; index < Settings.Length; ++index)
            {
                var left = Settings[index].Read();
                if (Equals(left, settings[index])) continue;
                outcome.why += $"{(outcome.why == "" ? "" : "; ")}left {Settings[index].Name} at {left ?? "none"} (it was {settings[index] ?? "none"})";
                if (outcome.code == 0) outcome.code = 1;
                Settings[index].Write(settings[index]);
            }
            outcome.reports = Keep(member, files);
            return outcome;
        }

        static readonly (string Name, Func<object> Read, Action<object> Write)[] Settings =
        {
            ("Time.captureDeltaTime", () => Time.captureDeltaTime, value => Time.captureDeltaTime = (float)value),
            ("Time.timeScale", () => Time.timeScale, value => Time.timeScale = (float)value),
            ("Time.fixedDeltaTime", () => Time.fixedDeltaTime, value => Time.fixedDeltaTime = (float)value),
            ("Time.maximumDeltaTime", () => Time.maximumDeltaTime, value => Time.maximumDeltaTime = (float)value),
            ("Application.targetFrameRate", () => Application.targetFrameRate, value => Application.targetFrameRate = (int)value),
            ("QualitySettings.vSyncCount", () => QualitySettings.vSyncCount, value => QualitySettings.vSyncCount = (int)value),
            ("GraphicsSettings.defaultRenderPipeline", () => Alive(GraphicsSettings.defaultRenderPipeline), value => GraphicsSettings.defaultRenderPipeline = (RenderPipelineAsset)value),
            ("QualitySettings.renderPipeline", () => Alive(QualitySettings.renderPipeline), value => QualitySettings.renderPipeline = (RenderPipelineAsset)value),
            ("LiberaFxQuality.Tier", () => LiberaFxQuality.Tier, value => LiberaFxQuality.Tier = (int)value),
            ("LiberaFxCpuSpriteGpu.Enabled", () => LiberaFxCpuSpriteGpu.Enabled, value => LiberaFxCpuSpriteGpu.Enabled = (bool)value),
            ("LiberaFxCpuSpriteBatches.Enabled", () => LiberaFxCpuSpriteBatches.Enabled, value => LiberaFxCpuSpriteBatches.Enabled = (bool)value)
        };

        // A destroyed asset is none.
        static object Alive(UnityEngine.Object asset) => asset ? asset : null;

        static Dictionary<string, (DateTime, long)> TextFiles(Member member) =>
            member.folders.Where(Directory.Exists).SelectMany(folder => Directory.GetFiles(folder, "*.txt")).Distinct()
                .ToDictionary(path => path, path => (File.GetLastWriteTimeUtc(path), new FileInfo(path).Length));

        // At once, because the next member may write the same file.
        static string[] Keep(Member member, Dictionary<string, (DateTime, long)> before)
        {
            var kept = new List<string>();
            foreach (var pair in TextFiles(member))
            {
                if (before.TryGetValue(pair.Key, out var old) && old == pair.Value) continue;
                var copy = member.logs + Path.GetFileName(pair.Key);
                try
                {
                    File.Copy(pair.Key, copy, true);
                    kept.Add(copy);
                }
                catch (IOException error) { Debug.LogWarning(pair.Key + " not kept: " + error.Message); }
            }
            return kept.ToArray();
        }
    }
}
