using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#290: an imported project.lfxsettings, the editor's list of the project's globals. In a Resources folder it is
    /// what <see cref="LiberaFxGlobals"/> knows the names, types and initial values from, also in a build.</summary>
    public sealed class LiberaFxGlobalsList : ScriptableObject
    {
        [SerializeField, HideInInspector] private string text = "";

        public string Text => text;

        public static LiberaFxGlobalsList Create(string json)
        {
            var list = CreateInstance<LiberaFxGlobalsList>();
            list.text = json;
            return list;
        }
    }
}
