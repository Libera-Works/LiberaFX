using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#526: the weights of the Controller, one for each module, and the button that puts the shipped materials on the renderer.</summary>
    [CustomEditor(typeof(LiberaFxPostProcessController))]
    public sealed class LiberaFxPostProcessControllerEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            var controller = (LiberaFxPostProcessController)target;
            if (controller.IsSecond)
                EditorGUILayout.HelpBox("This Controller does nothing: the scene already has another one.", MessageType.Warning);
            DrawDefaultInspector();
            foreach (var module in LiberaFxPostProcessSetup.Modules)
            {
                EditorGUI.BeginChangeCheck();
                var weight = EditorGUILayout.Slider(ObjectNames.NicifyVariableName(module.ToString()), controller.GetModuleWeight(module), 0, 1);
                if (!EditorGUI.EndChangeCheck()) continue;
                Undo.RecordObject(controller, "Change Module Weight");
                controller.SetModuleWeight(module, weight);
                EditorUtility.SetDirty(controller);
            }
            foreach (var item in LiberaFxPostProcessSetup.Incomplete())
            {
                EditorGUILayout.HelpBox("'" + item.name + "' does not have every material that effects can use for the screen.", MessageType.Info);
                if (GUILayout.Button("Add them to " + item.name)) LiberaFxPostProcessSetup.Add(item);
            }
        }
    }
}
