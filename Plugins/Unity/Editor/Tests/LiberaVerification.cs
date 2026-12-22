using System;
using System.Collections.Generic;
using System.Globalization;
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
    /// something behind can make a later one fail. One that is marked "loop" may go through Play mode before it ends.
    /// run-unity-verifications.py starts RunGroup for the entries marked "group" in verifications.json. LIBERAFX_VERIFICATION_GROUP
    /// names a JSON file with the members in their order, with their variables, and the file that gets one line per member.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaVerification
    {
        [Serializable] sealed class Variable { public string name; public string value; }
        [Serializable] sealed class Member
        {
            public string method;
            public bool quit;              // returns without End when it passed
            public bool loop;              // goes on after its method has returned, in Play mode or in the editor's loop, until End
            public string logs;            // the text files it wrote are copied to <logs><file name>
            public string[] folders;       // where it writes them
            public Variable[] variables;
        }
        [Serializable] sealed class Group { public string report; public Member[] members; }
        [Serializable] sealed class Outcome { public string method; public int code; public string why; public double seconds; public string[] reports; }

        [Serializable] sealed class TextFile { public string path; public long time; public long length; }

        /// <summary>Where the group is. Kept in SessionState, because entering Play mode loads the scripts anew.</summary>
        [Serializable] sealed class Progress
        {
            public string file;            // LIBERAFX_VERIFICATION_GROUP
            public int next;               // the member after the running one
            public bool ended;             // the running member said how it ended, or threw
            public int code;
            public string why = "";
            public double started;
            public Variable[] variables;   // the values before the member
            public string[] settings;
            public TextFile[] files;
            public string[] callbacks;     // the member's own in EditorApplication.update: a class may add one each time the scripts load
        }

        const string Key = "LiberaVerification.Group";
        const int SettleTicks = 3;   // after a member's end, for what it still has in EditorApplication.delayCall
        static Group group;
        static Progress progress;    // null outside a group
        static int settled;

        static LiberaVerification()
        {
            var saved = SessionState.GetString(Key, "");
            if (saved == "") return;
            progress = JsonUtility.FromJson<Progress>(saved);
            group = JsonUtility.FromJson<Group>(File.ReadAllText(progress.file));
            EditorApplication.update += Tick;
        }

        public static void End(int code)
        {
            if (progress == null) { EditorApplication.Exit(code); return; }
            if (progress.ended) return;   // the first one counts, as the Editor would have exited there
            progress.ended = true;
            progress.code = code;
            Save();
        }

        public static void RunGroup()
        {
            try
            {
                var file = Environment.GetEnvironmentVariable("LIBERAFX_VERIFICATION_GROUP");
                group = JsonUtility.FromJson<Group>(File.ReadAllText(file));
                progress = new Progress { file = file };
                EditorApplication.update += Tick;
                Continue();
            }
            catch (Exception error) { Fail(error); }
        }

        static void Save() => SessionState.SetString(Key, JsonUtility.ToJson(progress));

        static void Fail(Exception error)
        {
            Debug.LogException(error);
            EditorApplication.Exit(1);
        }

        /// <summary>Runs members until one goes on after its method has returned; Tick takes over then.</summary>
        static void Continue()
        {
            while (progress.next < group.members.Length)
            {
                var member = group.members[progress.next++];
                Begin(member);
                if (member.loop) return;   // also when it has ended: it may have asked for Play mode before
                Finish(member);
            }
            EditorApplication.update -= Tick;
            EditorApplication.Exit(0);   // the results are in the report
        }

        static void Tick()
        {
            if (!progress.ended) return;
            if (EditorApplication.isPlayingOrWillChangePlaymode)
            {
                if (EditorApplication.isPlaying) EditorApplication.isPlaying = false;
                settled = 0;
                return;
            }
            if (EditorApplication.isPlaying || EditorApplication.isCompiling || EditorApplication.isUpdating || ++settled < SettleTicks) return;
            settled = 0;
            try
            {
                Finish(group.members[progress.next - 1]);
                Continue();
            }
            catch (Exception error) { Fail(error); }
        }

        static void Begin(Member member)
        {
            // Python cuts the log at these lines; one member's part goes from its begin to the next begin.
            Debug.LogFormat(LogType.Log, LogOption.NoStacktrace, null, "LIBERA-VERIFICATION begin {0}", member.method);
            File.AppendAllText(group.report, JsonUtility.ToJson(new Outcome { method = member.method, why = "begin" }) + "\n");
            progress.variables = member.variables.Select(variable => new Variable { name = variable.name, value = Environment.GetEnvironmentVariable(variable.name) }).ToArray();
            progress.files = TextFiles(member).Values.ToArray();
            progress.settings = Settings.Select(setting => setting.Read()).ToArray();
            progress.callbacks = Callbacks(member).Select(callback => callback.Method.Name).ToArray();
            progress.started = EditorApplication.timeSinceStartup;
            progress.ended = false;
            progress.code = 0;
            progress.why = "";
            Save();
            try
            {
                foreach (var variable in member.variables) Environment.SetEnvironmentVariable(variable.name, variable.value);
                // An Editor starts with an empty scene. What a member leaves in statics, assets or native state is for the others to find.
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var dot = member.method.LastIndexOf('.');
                var method = TypeOf(member)?.GetMethod(member.method.Substring(dot + 1), BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic, null, Type.EmptyTypes, null);
                if (method == null) throw new MissingMethodException(member.method);
                method.Invoke(null, null);
                if (member.quit) End(0);
                else if (!progress.ended && !member.loop) Blame("returned without LiberaVerification.End");
            }
            catch (Exception error)
            {
                Debug.LogException(error is TargetInvocationException { InnerException: { } inner } ? inner : error);
                if (!progress.ended || progress.code <= 0) progress.code = 1;
                progress.ended = true;
                Save();
            }
        }

        static void Finish(Member member)
        {
            foreach (var variable in progress.variables) Environment.SetEnvironmentVariable(variable.name, string.IsNullOrEmpty(variable.value) ? null : variable.value);
            var seconds = EditorApplication.timeSinceStartup - progress.started;
            // A setting of the whole Editor that a member leaves changed is its own fault, whoever comes next. It is put back, so that the
            // others are not red for it too. The same for a callback that would go on during the others.
            for (var index = 0; index < Settings.Length; ++index)
            {
                var left = Settings[index].Read();
                if (left == progress.settings[index]) continue;
                Blame($"left {Settings[index].Name} at {left} (it was {progress.settings[index]})");
                Settings[index].Write(progress.settings[index]);
            }
            foreach (var callback in Callbacks(member))
            {
                if (progress.callbacks.Contains(callback.Method.Name)) continue;
                Blame($"left {callback.Method.Name} in EditorApplication.update");
                EditorApplication.update -= callback;
            }
            var outcome = new Outcome { method = member.method, code = progress.code, why = progress.why, seconds = seconds, reports = Keep(member) };
            Debug.LogFormat(LogType.Log, LogOption.NoStacktrace, null, "LIBERA-VERIFICATION end {0}: {1} {2}", member.method, outcome.code, outcome.why);
            File.AppendAllText(group.report, JsonUtility.ToJson(outcome) + "\n");
        }

        static EditorApplication.CallbackFunction[] Callbacks(Member member)
        {
            var owner = TypeOf(member)?.FullName ?? member.method;
            return (EditorApplication.update?.GetInvocationList() ?? Array.Empty<Delegate>()).Cast<EditorApplication.CallbackFunction>()
                .Where(callback => $"{callback.Method.DeclaringType?.FullName}+".StartsWith(owner + "+", StringComparison.Ordinal)).ToArray();
        }

        static void Blame(string why)
        {
            progress.why += (progress.why == "" ? "" : "; ") + why;
            if (progress.code == 0) progress.code = 1;
        }

        static Type TypeOf(Member member)
        {
            var name = member.method.Substring(0, member.method.LastIndexOf('.'));
            return AppDomain.CurrentDomain.GetAssemblies().Select(assembly => assembly.GetType(name)).FirstOrDefault(found => found != null);
        }

        // As text, so that the values from before the member are still there after its Play mode.
        static readonly (string Name, Func<string> Read, Action<string> Write)[] Settings =
        {
            ("Time.captureDeltaTime", () => Text(Time.captureDeltaTime), value => Time.captureDeltaTime = Number(value)),
            ("Time.timeScale", () => Text(Time.timeScale), value => Time.timeScale = Number(value)),
            ("Time.fixedDeltaTime", () => Text(Time.fixedDeltaTime), value => Time.fixedDeltaTime = Number(value)),
            ("Time.maximumDeltaTime", () => Text(Time.maximumDeltaTime), value => Time.maximumDeltaTime = Number(value)),
            ("Application.targetFrameRate", () => Text(Application.targetFrameRate), value => Application.targetFrameRate = (int)Number(value)),
            ("QualitySettings.vSyncCount", () => Text(QualitySettings.vSyncCount), value => QualitySettings.vSyncCount = (int)Number(value)),
            ("GraphicsSettings.defaultRenderPipeline", () => Text(GraphicsSettings.defaultRenderPipeline), value => GraphicsSettings.defaultRenderPipeline = Pipeline(value)),
            ("QualitySettings.renderPipeline", () => Text(QualitySettings.renderPipeline), value => QualitySettings.renderPipeline = Pipeline(value)),
            ("LiberaFxQuality.Tier", () => Text(LiberaFxQuality.Tier), value => LiberaFxQuality.Tier = (int)Number(value)),
            ("LiberaFxCpuSpriteGpu.Enabled", () => LiberaFxCpuSpriteGpu.Enabled.ToString(), value => LiberaFxCpuSpriteGpu.Enabled = bool.Parse(value)),
            ("LiberaFxCpuSpriteBatches.Enabled", () => LiberaFxCpuSpriteBatches.Enabled.ToString(), value => LiberaFxCpuSpriteBatches.Enabled = bool.Parse(value))
        };

        const string None = "none";
        static string Text(float value) => value.ToString("R", CultureInfo.InvariantCulture);
        static float Number(string value) => float.Parse(value, CultureInfo.InvariantCulture);

        // A destroyed asset is none; one that is in no file has a name that is no path.
        static string Text(RenderPipelineAsset asset) =>
            !asset ? None : AssetDatabase.GetAssetPath(asset) is { Length: > 0 } path ? path : $"'{asset.name}', which is in no file";
        static RenderPipelineAsset Pipeline(string path) => path == None ? null : AssetDatabase.LoadAssetAtPath<RenderPipelineAsset>(path);

        static Dictionary<string, TextFile> TextFiles(Member member) =>
            member.folders.Where(Directory.Exists).SelectMany(folder => Directory.GetFiles(folder, "*.txt")).Distinct()
                .ToDictionary(path => path, path => new TextFile { path = path, time = File.GetLastWriteTimeUtc(path).Ticks, length = new FileInfo(path).Length });

        // At once, because the next member may write the same file.
        static string[] Keep(Member member)
        {
            var kept = new List<string>();
            var before = progress.files.ToDictionary(file => file.path);
            foreach (var pair in TextFiles(member))
            {
                if (before.TryGetValue(pair.Key, out var old) && old.time == pair.Value.time && old.length == pair.Value.length) continue;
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
