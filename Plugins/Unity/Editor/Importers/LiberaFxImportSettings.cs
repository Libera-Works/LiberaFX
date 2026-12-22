using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#357: where the textures and materials of an effect are (docs/design/material-export.md, 9.2).</summary>
    public enum LiberaFxAssetPlace
    {
        [InspectorName("As the project")] AsProject,
        [InspectorName("Beside the effect")] BesideEffect,
        [InspectorName("Inside the effect")] InsideEffect
    }

    /// <summary>
    /// #357: the project's choice for the textures and materials of an imported effect (Project Settings > LIBERA FX Import;
    /// stored in ProjectSettings/LiberaFxImport.json so the team shares it). It decides about those that have no asset yet:
    /// what was made stays linked. The import settings of one effect can say otherwise for all of its own.
    /// </summary>
    [FilePath("ProjectSettings/LiberaFxImport.json", FilePathAttribute.Location.ProjectFolder)]
    public sealed class LiberaFxImportSettings : ScriptableSingleton<LiberaFxImportSettings>
    {
        [SerializeField] private bool keepInside;

        /// <summary>False (the default): an import makes them as assets beside the effect. True: it keeps them inside.</summary>
        public bool KeepInside
        {
            get => keepInside;
            set { keepInside = value; Save(true); }
        }

        [SettingsProvider]
        private static SettingsProvider Provider() => new SettingsProvider("Project/LIBERA FX Import", SettingsScope.Project)
        {
            guiHandler = _ =>
            {
                var inside = EditorGUILayout.Popup(new GUIContent("Textures and Materials",
                    "Where an imported .lfxp has its textures. Beside the effect: as assets that you can see, pick and edit. " +
                    "Inside the effect: no files. What was made already stays linked."),
                    instance.KeepInside ? 1 : 0, new[] { "Beside the effect", "Inside the effect" }) == 1;
                if (inside != instance.KeepInside) instance.KeepInside = inside;
            }
        };
    }
}
