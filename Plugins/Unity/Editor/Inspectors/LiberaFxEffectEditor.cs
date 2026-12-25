using System;
using System.Collections.Generic;
using System.Linq;
using LiberaFx.Unity;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #424: the effect's Input Properties under its settings, each with an editor of its type. A value of this effect is bold and
    /// has a button that goes back to the Initial value of the package.
    /// </summary>
    [CustomEditor(typeof(LiberaFxEffect)), CanEditMultipleObjects]
    public sealed class LiberaFxEffectEditor : UnityEditor.Editor
    {
        private byte[] read;
        private bool screen;
        private List<LiberaFxGameIoPort> ports = new List<LiberaFxGameIoPort>();

        /// <summary>The Input Properties that the selected effects have in common: all of them play one package, or none.</summary>
        internal IReadOnlyList<LiberaFxGameIoPort> Ports()
        {
            var package = serializedObject.FindProperty("package");
            var bytes = package.hasMultipleDifferentValues ? null : (package.objectReferenceValue as LiberaFxEffectAsset)?.PackageBytes;
            if (ReferenceEquals(bytes, read)) return ports;
            read = bytes;
            var all = LiberaFxPackage.ReadGameIoPorts(bytes);
            ports = all.Where(port => port.InitialValue != null).ToList();
            screen = all.Any(port => LiberaFxEffect.GivesScreenValues(port.Name)); // #526
            return ports;
        }

        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            serializedObject.Update();
            var list = Ports();
            if (screen && !LiberaFxPostProcessController.Any)
                EditorGUILayout.HelpBox("This effect " + LiberaFxPostProcessController.MissingText, MessageType.Warning);
            if (list.Count == 0) return;
            EditorGUILayout.Space();
            EditorGUILayout.LabelField(new GUIContent("Input Properties", "What this effect starts its Input Properties with, until the game sets a value."), EditorStyles.boldLabel);
            foreach (var port in list) Draw(port);
        }

        private void Draw(LiberaFxGameIoPort port)
        {
            var own = Own(port, out var mixed);
            var values = own ?? port.InitialValue.ToArray();
            using (new EditorGUILayout.HorizontalScope())
            {
                var label = new GUIContent(port.Name, own == null && !mixed ? "The effect's Initial value." : "The effect's Initial value is " + Text(port, port.InitialValue) + ".");
                var weight = EditorStyles.label.fontStyle;
                EditorStyles.label.fontStyle = own != null || mixed ? FontStyle.Bold : weight;
                EditorGUI.showMixedValue = mixed;
                EditorGUI.BeginChangeCheck();
                var edited = Field(port, label, values);
                var changed = EditorGUI.EndChangeCheck();
                EditorGUI.showMixedValue = false;
                EditorStyles.label.fontStyle = weight;
                if (changed) Store(port, edited);
                using (new EditorGUI.DisabledScope(own == null && !mixed))
                    if (GUILayout.Button(new GUIContent("Reset", "Back to " + Text(port, port.InitialValue)), EditorStyles.miniButton, GUILayout.Width(46))) Store(port, null);
            }
        }

        private static double[] Field(LiberaFxGameIoPort port, GUIContent label, double[] values)
        {
            float Lane(int lane) => (float)values[lane];
            if (port.IsBool) return new double[] { EditorGUILayout.Toggle(label, values[0] != 0) ? 1 : 0 };
            if (port.IsColor)
            {
                var color = EditorGUILayout.ColorField(label, new Color(Lane(0), Lane(1), Lane(2), Lane(3)), true, true, true);
                return new double[] { color.r, color.g, color.b, color.a };
            }
            switch (port.Width)
            {
                case 1: return new double[] { EditorGUILayout.FloatField(label, Lane(0)) };
                case 2: { var two = EditorGUILayout.Vector2Field(label, new Vector2(Lane(0), Lane(1))); return new double[] { two.x, two.y }; }
                case 3: { var three = EditorGUILayout.Vector3Field(label, new Vector3(Lane(0), Lane(1), Lane(2))); return new double[] { three.x, three.y, three.z }; }
                default: { var four = EditorGUILayout.Vector4Field(label, new Vector4(Lane(0), Lane(1), Lane(2), Lane(3))); return new double[] { four.x, four.y, four.z, four.w }; }
            }
        }

        internal static string Text(LiberaFxGameIoPort port, IReadOnlyList<double> values) => port.IsBool ? values[0] != 0 ? "on" : "off"
            : string.Join(", ", values.Select(value => value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture)));

        /// <summary>The value of the selected effects, or null: that of the package. mixed: they do not have the same.</summary>
        internal double[] Own(LiberaFxGameIoPort port, out bool mixed)
        {
            double[] first = null;
            mixed = false;
            for (var index = 0; index < targets.Length; ++index)
            {
                using var single = new SerializedObject(targets[index]);
                var values = Entry(single.FindProperty("initialProperties"), port.Name) is var at && at >= 0 ? Read(single.FindProperty("initialProperties").GetArrayElementAtIndex(at)) : null;
                if (values != null && values.Length != port.Width) values = null; // of another package
                if (index == 0) first = values;
                else mixed |= !(first ?? port.InitialValue).SequenceEqual(values ?? port.InitialValue);
            }
            return first;
        }

        /// <summary>Gives every selected effect the value; null, or the package's own value: back to the package.</summary>
        internal void Store(LiberaFxGameIoPort port, double[] values)
        {
            if (values != null && values.SequenceEqual(port.InitialValue)) values = null;
            foreach (var target in targets)
            {
                using var single = new SerializedObject(target);
                var list = single.FindProperty("initialProperties");
                var at = Entry(list, port.Name);
                if (values == null)
                {
                    if (at >= 0) list.DeleteArrayElementAtIndex(at);
                }
                else
                {
                    if (at < 0) list.InsertArrayElementAtIndex(at = list.arraySize);
                    var item = list.GetArrayElementAtIndex(at);
                    item.FindPropertyRelative("name").stringValue = port.Name;
                    var lanes = item.FindPropertyRelative("values");
                    lanes.arraySize = values.Length;
                    for (var lane = 0; lane < values.Length; ++lane) lanes.GetArrayElementAtIndex(lane).doubleValue = values[lane];
                }
                if (single.ApplyModifiedProperties()) ((LiberaFxEffect)target).RefreshInitialProperties();
            }
            serializedObject.Update();
        }

        private static int Entry(SerializedProperty list, string name)
        {
            for (var index = 0; index < list.arraySize; ++index)
                if (list.GetArrayElementAtIndex(index).FindPropertyRelative("name").stringValue == name) return index;
            return -1;
        }

        private static double[] Read(SerializedProperty item)
        {
            var lanes = item.FindPropertyRelative("values");
            return Enumerable.Range(0, lanes.arraySize).Select(lane => lanes.GetArrayElementAtIndex(lane).doubleValue).ToArray();
        }
    }
}
