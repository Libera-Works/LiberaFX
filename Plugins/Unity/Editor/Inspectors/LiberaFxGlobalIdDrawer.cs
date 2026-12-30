using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #290 (docs/design/game-api.md §9.3): choose a global of the project by its name, on every field of the type
    /// LiberaFxGlobalId. The names come from the project.lfxsettings in a Resources folder, as in the game; what is stored is
    /// the id alone, so a rename changes nothing in the game. [LiberaFxGlobal(kind)] on the field offers that kind alone.
    /// </summary>
    [CustomPropertyDrawer(typeof(LiberaFxGlobalId))]
    public sealed class LiberaFxGlobalIdDrawer : PropertyDrawer
    {
        public override void OnGUI(Rect position, SerializedProperty property, GUIContent label)
        {
            var id = IdOf(property);
            label = EditorGUI.BeginProperty(position, label, property);
            position = EditorGUI.PrefixLabel(position, label);
            var indent = EditorGUI.indentLevel;
            EditorGUI.indentLevel = 0;
            var text = id.hasMultipleDifferentValues ? "\u2014" : LiberaFxGlobalChoices.Label(id.stringValue);
            if (EditorGUI.DropdownButton(position, new GUIContent(text, LiberaFxGlobalChoices.Find(id.stringValue)?.note ?? text), FocusType.Keyboard))
                Menu(property, fieldInfo?.GetCustomAttribute<LiberaFxGlobalAttribute>()?.Kind).DropDown(position);
            EditorGUI.indentLevel = indent;
            EditorGUI.EndProperty();
        }

        private static SerializedProperty IdOf(SerializedProperty property) => property.FindPropertyRelative("id");

        /// <summary>Stores the id that was chosen, for every object the property belongs to. Empty: none.</summary>
        internal static void Pick(SerializedProperty property, string id)
        {
            property.serializedObject.Update();
            IdOf(property).stringValue = id;
            property.serializedObject.ApplyModifiedProperties();
        }

        private static GenericMenu Menu(SerializedProperty property, LiberaFxGlobalKind? kind)
        {
            var menu = new GenericMenu();
            var target = property.Copy(); // the one that was given moves on to the next field
            var now = IdOf(target);
            void Add(string id) => menu.AddItem(new GUIContent(LiberaFxGlobalChoices.Label(id)),
                !now.hasMultipleDifferentValues && LiberaFxGlobalChoices.Same(now.stringValue, id), () => Pick(target, id));
            Add("");
            var choices = LiberaFxGlobalChoices.OfKind(kind);
            foreach (var entry in choices) Add(entry.id);
            if (choices.Count == 0) menu.AddDisabledItem(new GUIContent(LiberaFxGlobalChoices.Problem ?? "The list has no such global."));
            return menu;
        }
    }

    // The list of the project.lfxsettings that the game uses. The imported asset has what a game needs; names and notes for people are in the file.
    internal static class LiberaFxGlobalChoices
    {
        [Serializable] internal sealed class Entry { public string id, name, kind, type, note; }
        [Serializable] private sealed class File { public Entry[] globalGameIo; }

        private static readonly string[] Kinds = { "inputProperty", "inputSignal", "outputSignal" }; // LiberaFxGlobalKind
        private static readonly string[] KindNames = { "Input Property", "Input Signal", "Output Signal" };
        private static string read, why;
        private static Entry[] entries;

        private static Entry[] Entries()
        {
            var asset = Resources.Load<LiberaFxGlobalsList>("project");
            var path = asset ? AssetDatabase.GetAssetPath(asset) : null;
            var now = path == null ? null : path + " " + AssetDatabase.GetAssetDependencyHash(path);
            if (entries != null && now == read) return entries;
            read = now;
            var text = path == null ? null : System.IO.File.ReadAllText(path);
            entries = Array.Empty<Entry>();
            why = text == null ? "No list of globals. Put project.lfxsettings into a folder named Resources." : null;
            if (text == null) return entries;
            try
            {
                var all = JsonUtility.FromJson<File>(text)?.globalGameIo ?? Array.Empty<Entry>();
                entries = all.Where(entry => Guid.TryParse(entry.id, out _) && !string.IsNullOrEmpty(entry.name) && Kinds.Contains(entry.kind)).ToArray();
            }
            catch (ArgumentException) { why = "The list of globals (project.lfxsettings) cannot be read."; }
            return entries;
        }

        /// <summary>Why there is no list; null when there is one.</summary>
        internal static string Problem { get { Entries(); return why; } }

        internal static List<Entry> OfKind(LiberaFxGlobalKind? kind) => Entries().Where(entry => kind == null || entry.kind == Kinds[(int)kind]).ToList();

        internal static Entry Find(string id) => Entries().FirstOrDefault(entry => Same(entry.id, id));

        internal static bool Same(string left, string right) => string.IsNullOrEmpty(left) || string.IsNullOrEmpty(right)
            ? string.IsNullOrEmpty(left) && string.IsNullOrEmpty(right)
            : left == right || Guid.TryParse(left, out var first) && Guid.TryParse(right, out var second) && first == second;

        /// <summary>"Wind (Input Property, Vector3)". An id that the list does not have is shown as such.</summary>
        internal static string Label(string id)
        {
            if (string.IsNullOrEmpty(id)) return "None";
            var entry = Find(id);
            if (entry == null) return (Problem == null ? "Not in the list: " : "No list: ") + id;
            return entry.name + " (" + KindNames[Array.IndexOf(Kinds, entry.kind)] + (string.IsNullOrEmpty(entry.type) ? ")" : ", " + entry.type + ")");
        }
    }
}
