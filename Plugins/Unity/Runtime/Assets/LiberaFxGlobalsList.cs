using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#290: an imported project.lfxsettings, the editor's list of the project's globals and render target slots. In a Resources
    /// folder it is what <see cref="LiberaFxGlobals"/> knows the names, types and initial values from, and
    /// <see cref="LiberaFxRenderTargetSlots"/> the slots, also in a build.</summary>
    public sealed class LiberaFxGlobalsList : ScriptableObject
    {
        [SerializeField, HideInInspector] private string text = "";
        [SerializeField, HideInInspector] private byte[] renderTargetSlots; // #589: the block of LiberaFxRenderTargetSlots

        public string Text => text;
        internal byte[] RenderTargetSlots => renderTargetSlots;

        public static LiberaFxGlobalsList Create(string json, byte[] renderTargetSlots = null)
        {
            var list = CreateInstance<LiberaFxGlobalsList>();
            list.text = json;
            list.renderTargetSlots = renderTargetSlots;
            return list;
        }
    }
}
