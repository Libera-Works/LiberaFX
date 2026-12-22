using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #290 (docs/design/game-api.md §9.3): choose a global in the Inspector, an id that the list does not have, and a list that
    /// changes while the editor is open. The same table as Unreal's Libera.Runtime.GlobalPicker and Godot's globals_picker_smoke.
    /// </summary>
    public static class LiberaGlobalPickerVerification
    {
        const string Folder = "Assets/LiberaGlobalPicker", ListFile = Folder + "/Resources/project.lfxsettings", Saved = Folder + "/picked.asset";
        static readonly List<string> failures = new List<string>();

        static string Id(int first) => first.ToString("x2") + "b2c3d4-e5f6-4789-8abc-def012345678";

        public static void Run()
        {
            Exception failure = null;
            failures.Clear();
            try
            {
                Directory.CreateDirectory(Folder + "/Resources");
                Write("Wind");
                Scenario();
            }
            catch (Exception error) { failure = error; }
            finally { AssetDatabase.DeleteAsset(Folder); }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Global picker FAILED: " + failure);
            else Debug.Log("PASS: Unity's picker for global ids: choose, an unknown id, a list that changes");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Write(string wind) => Import("{\"globalGameIo\":[" +
            "{\"id\":\"" + Id(0x11) + "\",\"name\":\"" + wind + "\",\"kind\":\"inputProperty\",\"type\":\"Vector3\",\"initial\":[1,0,0]}," +
            "{\"id\":\"" + Id(0x21) + "\",\"name\":\"Lightning\",\"kind\":\"inputSignal\"}," +
            "{\"id\":\"" + Id(0x31) + "\",\"name\":\"Boom\",\"kind\":\"outputSignal\",\"type\":\"Float\"}]}");

        static void Import(string text)
        {
            File.WriteAllText(ListFile, text);
            AssetDatabase.ImportAsset(ListFile, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
        }

        static void Scenario()
        {
            Equal(1, TypeCache.GetTypesWithAttribute<CustomPropertyDrawer>().SelectMany(type => type.GetCustomAttributes<CustomPropertyDrawer>())
                .Count(drawer => Equals(typeof(CustomPropertyDrawer).GetField("m_Type", BindingFlags.Instance | BindingFlags.NonPublic)?.GetValue(drawer), typeof(LiberaFxGlobalId))),
                "one drawer for the type");
            Equal("Wind Lightning Boom", Names(null), "all kinds");
            var heard = typeof(LiberaGlobalPickerTestAsset).GetField("heard").GetCustomAttribute<LiberaFxGlobalAttribute>().Kind;
            Equal("Lightning", Names(heard), "one kind");

            var asset = ScriptableObject.CreateInstance<LiberaGlobalPickerTestAsset>();
            var fields = new SerializedObject(asset);
            string Label(string field)
            {
                fields.Update();
                return LiberaFxGlobalChoices.Label(fields.FindProperty(field + ".id").stringValue);
            }
            void Pick(string field, int id) => LiberaFxGlobalIdDrawer.Pick(fields.FindProperty(field), Id(id));

            Equal("None", Label("any"), "nothing chosen");
            Pick("any", 0x11);
            Pick("heard", 0x21);
            Equal("Wind (Input Property, Vector3)", Label("any"), "the name and what it is");
            Equal("Lightning (Input Signal)", Label("heard"), "a Signal without a value");
            Check(asset.any == new LiberaFxGlobalId(Id(0x11)) && asset.heard == new LiberaFxGlobalId(Id(0x21)), "the game's side has the ids");

            Equal("Wind (Input Property, Vector3)", Label("preset"), "a default from code");
            Pick("preset", 0x31);
            Check(asset.preset == new LiberaFxGlobalId(Id(0x31)), "a choice replaces a default from code: " + asset.preset);

            Pick("any", 0x77);
            Equal("Not in the list: " + Id(0x77), Label("any"), "an unknown id is shown");
            AssetDatabase.CreateAsset(asset, Saved);
            Pick("heard", 0x21);
            AssetDatabase.SaveAssets();
            Resources.UnloadAsset(asset);
            asset = AssetDatabase.LoadAssetAtPath<LiberaGlobalPickerTestAsset>(Saved);
            fields = new SerializedObject(asset);
            Check(asset.any == new LiberaFxGlobalId(Id(0x77)), "an unknown id is kept when it is saved and loaded: " + asset.any);
            Check(asset.preset == new LiberaFxGlobalId(Id(0x31)), "what was chosen in place of a default, after loading: " + asset.preset);

            // The LIBERA editor saves a rename while Unity is open: the same id has the new name.
            Pick("any", 0x11);
            Write("WindDirection");
            Equal("WindDirection (Input Property, Vector3)", Label("any"), "the new name");
            Check(asset.any == new LiberaFxGlobalId(Id(0x11)), "the same id");
            Import("{ no");
            Check(LiberaFxGlobalChoices.OfKind(null).Count == 0 && LiberaFxGlobalChoices.Problem != null, "nothing to choose, and the menu says why");
            Equal("No list: " + Id(0x11), Label("any"), "the id is still there");
            AssetDatabase.DeleteAsset(ListFile);
            Check(LiberaFxGlobalChoices.Problem != null, "no list at all");
            Write("Wind");
            Equal("Wind (Input Property, Vector3)", Label("any"), "the list is back");

            var other = ScriptableObject.CreateInstance<LiberaGlobalPickerTestAsset>();
            LiberaFxGlobalIdDrawer.Pick(new SerializedObject(new Object[] { asset, other }).FindProperty("any"), Id(0x31));
            Check(asset.any == other.any && other.any == new LiberaFxGlobalId(Id(0x31)), "chosen for two objects");
            Object.DestroyImmediate(other);
        }

        static string Names(LiberaFxGlobalKind? kind) => string.Join(" ", LiberaFxGlobalChoices.OfKind(kind).Select(entry => entry.name));

        static void Equal<T>(T expected, T actual, string what) => Check(Equals(expected, actual), what + ": expected '" + expected + "', got '" + actual + "'");
        static void Check(bool passed, string what) { if (!passed) failures.Add(what); }
    }
}
